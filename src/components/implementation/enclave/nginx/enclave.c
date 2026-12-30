/*
 * enclave.c (enclave/nginx, w12) -- the errand entry and the continuation of the nginx enclave.
 *
 * All of nginx runs in this component, on its own static stack, executed by the guest's vCPU
 * thread. A guest process (cos-vmimg/programs/encnginx.c) starts it with RUN. When nginx needs
 * Linux, enc_bounce writes the request into page 0 of the shared buffer, saves nginx's context
 * and switches back to the errand that is running it, which returns ENC_SYSCALL. The guest
 * process performs the call (it may sleep in it: that is how epoll_wait gives the vCPU back to
 * Linux), writes page 1, and re-invokes with RESUME.
 *
 * What w9's microbenchmark (../bench) did not need and this does:
 *   - nginx and OpenSSL use vector registers. They are caller-saved, so nothing live is lost over
 *     enc_bounce, but their contents are the enclave's: enc_leave clears them, and the
 *     caller-saved general registers, before the guest runs.
 *   - The guest chooses MXCSR and the x87 state the errand arrives with: enc_enter resets both.
 *   - The program may call exit: ENC_EXITED.
 *
 * nginx never calls another component: memmgr is used once, in enclave_attach, on the stub stack.
 */
#include <string.h>
#include "enc_int.h"

#ifdef ENC_HOST /* check/: the same file in a Linux process */
typedef unsigned long word_t;
#else
#include <enclave.h>
#include <cos_component.h>
#include <llprint.h>
#include <memmgr.h>
#endif

extern int ngx_main(int argc, char **argv);
void       enc_libc_init(void);

static unsigned char *enc_buf; /* the shared buffer, this component's mapping */
static word_t         buf_len, buf_gpa, nerrands;

struct cont {
	word_t sp, ip;
};
static struct cont prog_ctx, caller_ctx;

/*
 * enc_enter(save = caller, load = program): from the errand to nginx.
 * enc_leave(save = program, load = caller): from nginx to the errand, clearing what the guest
 * would otherwise see. The six callee-saved registers are pushed and popped on each side, so
 * after enc_leave they hold the errand entry's own values.
 */
void enc_enter(struct cont *save, struct cont *load);
void enc_leave(struct cont *save, struct cont *load);
void enc_prog_start(void);
__asm__(".text\n"
	".align 16\n"
	".globl enc_enter\n"
	".type enc_enter, @function\n"
	"enc_enter:\n\t"
	"fninit\n\t"
	"pushq $0x1f80\n\t" /* MXCSR: all exceptions masked, round to nearest */
	"ldmxcsr (%rsp)\n\t"
	"addq $8, %rsp\n\t"
	"cld\n\t"
	"jmp enc_swtch\n"
	".align 16\n"
	".globl enc_leave\n"
	".type enc_leave, @function\n"
	"enc_leave:\n\t"
	"vzeroall\n\t"
	"xorl %eax, %eax\n\t"
	"xorl %ecx, %ecx\n\t"
	"xorl %edx, %edx\n\t"
	"xorl %r8d, %r8d\n\t"
	"xorl %r9d, %r9d\n\t"
	"xorl %r10d, %r10d\n\t"
	"xorl %r11d, %r11d\n"
	"enc_swtch:\n\t"
	"pushq %rbp\n\t"
	"pushq %rbx\n\t"
	"pushq %r12\n\t"
	"pushq %r13\n\t"
	"pushq %r14\n\t"
	"pushq %r15\n\t"
	"movq %rsp, 0(%rdi)\n\t"
	"leaq 1f(%rip), %rax\n\t"
	"movq %rax, 8(%rdi)\n\t"
	"movq 0(%rsi), %rsp\n\t"
	"movq 8(%rsi), %rax\n\t"
	"xorl %edi, %edi\n\t"
	"xorl %esi, %esi\n\t"
	"jmpq *%rax\n"
	"1:\n\t"
	"popq %r15\n\t"
	"popq %r14\n\t"
	"popq %r13\n\t"
	"popq %r12\n\t"
	"popq %rbx\n\t"
	"popq %rbp\n\t"
	"ret\n"
	".align 16\n"
	".globl enc_prog_start\n"
	".type enc_prog_start, @function\n"
	"enc_prog_start:\n\t"
	"xorq %rbp, %rbp\n\t"
	"call enc_prog_main\n\t"
	"ud2\n");

/*
 * nginx's stack. The errand's stub stack is discarded at every return to the guest, so nginx
 * cannot live on it. The top 64 bytes hold the thread words Composite's libraries look for.
 */
#ifndef COS_STACK_SZ
#define COS_STACK_SZ 8192
#endif
#define ENC_STK_SZ  (512 * 1024)
#define ENC_STK_RSV 64
static unsigned char prog_stack[ENC_STK_SZ] __attribute__((aligned(COS_STACK_SZ)));

static enum { PROG_IDLE, PROG_RUNNING, PROG_WAITING, PROG_DEAD } prog_state;
static long          prog_status; /* what RUN or RESUME returns when nginx switches back */
static unsigned long seq;

long
enc_bounce(long nr, unsigned long ptrs, long a0, long a1, long a2, long a3, long a4, long a5)
{
	volatile struct enc_nreq *q = (volatile struct enc_nreq *)(enc_buf + ENC_REQ_OFF);
	volatile struct enc_resp *p = (volatile struct enc_resp *)(enc_buf + ENC_RESP_OFF);
	unsigned long s = ++seq;
	long r;

	q->nr   = nr;
	q->a[0] = a0;
	q->a[1] = a1;
	q->a[2] = a2;
	q->a[3] = a3;
	q->a[4] = a4;
	q->a[5] = a5;
	q->ptrs = ptrs;
	q->seq  = s;
	enc_st.nbounces++;
	if (nr >= 0 && nr < ENC_NR_MAX) enc_st.by_nr[nr]++;

	prog_state  = PROG_WAITING;
	prog_status = ENC_SYSCALL;
	enc_leave(&prog_ctx, &caller_ctx);

	r = p->ret; /* read once: the guest can change it at any time */
	if (p->seq != s) {
		enc_st.nreject++;
		enc_st.last_reject_nr = (unsigned long)nr;
		return -5; /* -EIO: an answer to another call */
	}

	return r;
}

void
enc_exit(long status)
{
	volatile struct enc_nreq *q = (volatile struct enc_nreq *)(enc_buf + ENC_REQ_OFF);

	q->a[0]     = status;
	prog_state  = PROG_DEAD; /* its static state is used up: one run per boot */
	prog_status = ENC_EXITED;
	enc_leave(&prog_ctx, &caller_ctx);
	__builtin_unreachable();
}

void enc_prog_main(void) __attribute__((noreturn, used));
void
enc_prog_main(void)
{
	static char *argv[] = { "nginx", "-p", "/nginx", "-c", "/nginx/conf/nginx.conf", NULL };

	enc_libc_init();
	enc_exit(ngx_main(5, argv));
}

static long
op_run(word_t prog, word_t epoch)
{
	word_t top;

	if (!enc_buf) return ENC_ENOBUF;
	if (prog != ENC_PROG_NGINX) return ENC_EINVAL;
	if (prog_state != PROG_IDLE) return ENC_EBUSY;

	top = (word_t)(prog_stack + ENC_STK_SZ);
#ifndef ENC_HOST
	{
		word_t stub_top = ((word_t)__builtin_frame_address(0) & ~((word_t)COS_STACK_SZ - 1)) + COS_STACK_SZ;

		memcpy((void *)(top - 4 * sizeof(word_t)), (void *)(stub_top - 4 * sizeof(word_t)), 4 * sizeof(word_t));
	}
#endif
	enc_sys_init(enc_buf + ENC_NDATA_OFF, ENC_NDATA_LEN, (long)epoch);
	seq         = 0;
	prog_ctx.sp = top - ENC_STK_RSV;
	prog_ctx.ip = (word_t)enc_prog_start;
	prog_state  = PROG_RUNNING;
	enc_enter(&caller_ctx, &prog_ctx);

	return prog_status;
}

static long
op_resume(void)
{
	if (prog_state != PROG_WAITING) return ENC_ESTATE;
	prog_state = PROG_RUNNING;
	enc_enter(&caller_ctx, &prog_ctx);

	return prog_status;
}

static inline unsigned long
tsc(void)
{
	unsigned int a, d;

	__asm__ __volatile__("lfence\n\trdtsc" : "=a"(a), "=d"(d));

	return ((unsigned long)d << 32) | a;
}

static int timing; /* check only: off unless the guest asks */

static long
op_resume_timed(void)
{
	unsigned long t0 = tsc();
	long          r  = op_resume();

	enc_st.t_cycles += tsc() - t0;
	enc_st.t_n++;

	return r;
}

static long
op_timing(word_t on)
{
	enc_st.t_n = enc_st.t_cycles = 0;
	timing     = on == 1;

	return 0;
}

static long
op_stats(word_t off)
{
	if (!enc_buf) return ENC_ENOBUF;
	if (off > buf_len || sizeof(enc_st) > buf_len - off) return ENC_ERANGE;
	memcpy(enc_buf + off, &enc_st, sizeof(enc_st));

	return 0;
}

word_t
enclave_op(word_t op, word_t a, word_t b, word_t c)
{
	long ret;

	nerrands++;
	switch (op) {
	case ENC_OP_RESUME:   ret = timing ? op_resume_timed() : op_resume(); break;
	case ENC_OP_RUN:      ret = op_run(a, b); break;
	case ENC_OP_INFO_GPA: ret = enc_buf ? (long)buf_gpa : ENC_ENOBUF; break;
	case ENC_OP_INFO_LEN: ret = enc_buf ? (long)buf_len : ENC_ENOBUF; break;
	case ENC_OP_COUNTERS: ret = (long)nerrands; break;
	case ENC_OP_STATS:    ret = op_stats(a); break;
	case ENC_OP_TIMING:   ret = op_timing(a); break;
	default:              ret = ENC_EINVAL; break;
	}

	return (word_t)ret;
}

#ifdef ENC_HOST
void
enc_host_attach(void *buf, unsigned long len)
{
	enc_buf = buf;
	buf_len = len;
}
#else
word_t
enclave_attach(word_t shm_id, word_t gpa, word_t len, word_t unused)
{
	vaddr_t       addr = 0;
	unsigned long npages;

	if (enc_buf) return (word_t)ENC_EBUSY;
	npages = memmgr_shared_page_map_aligned((cbuf_t)shm_id, PAGE_SIZE_4K, &addr);
	if (npages == 0 || addr == 0 || npages * PAGE_SIZE_4K < len || len < ENC_NDATA_OFF + ENC_NDATA_LEN) {
		printc("enclave: attach of shm %lu failed (%lu pages at %lx for %lu bytes)\n", shm_id, npages, addr, len);
		return (word_t)ENC_EINVAL;
	}
	buf_len = len;
	buf_gpa = gpa;
	enc_buf = (unsigned char *)addr;
	printc("enclave: nginx, buffer attached: %lu KB, guest-physical %lx\n", len / 1024, gpa);

	return 0;
}

void
cos_init(void)
{
	printc("enclave: component %ld holds nginx; stack %d KB\n", cos_compid(), ENC_STK_SZ / 1024);
}

void
parallel_main(coreid_t cid)
{
}
#endif
