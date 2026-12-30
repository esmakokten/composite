/*
 * variant.c -- the enclave's nginx as a plain Linux process, with parts of the enclave's software
 * taken out, to measure what each part costs (variants.sh builds them; hostrun.c is the full set).
 *
 *   V_DIRECT   every call that would leave the enclave is made at once by the C library's system-call
 *              function: no copy, no check, no request record, no register switch.
 *   V_LAYER    enc_sys.c as in the enclave (copies and checks), but enc_bounce makes the call itself:
 *              no request record, no guest loop, no register clearing or stack switch.
 *
 *   V_HELPER   V_LAYER, but enc_bounce writes the request record and the helper's half reads it, makes the
 *              call and writes the answer, as the guest process does: still no register clearing or
 *              stack switch.
 *
 * Calls the enclave answers inside (memory, time, its configuration files) stay inside in all three.
 */
#include <stddef.h>
#include <string.h>
#include "enc_int.h"

static unsigned char shm[2 << 20] __attribute__((aligned(4096)));
int  ngx_main(int argc, char **argv);
void enc_libc_init(void);
long cos_syscall_handler(int nr, long a, long b, long c, long d, long e, long f, long g);

static inline long
raw(long nr, long a, long b, long c, long d, long e, long f)
{
	register long r10 __asm__("r10") = d, r8 __asm__("r8") = e, r9 __asm__("r9") = f;
	long ret;

	__asm__ __volatile__("syscall" : "=a"(ret) : "a"(nr), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9)
			     : "rcx", "r11", "memory");
	return ret;
}

/* The port is this process's own, and /nginx/... is relative to the working directory (hostrun.c). */
static long
call(long nr, long a, long b, long c, long d, long e, long f)
{
	static unsigned char sa[128];

	if (nr == 49 /* bind */) {
		memcpy(sa, (void *)b, (unsigned long)c);
		sa[2] = HOST_PORT >> 8;
		sa[3] = HOST_PORT & 0xff;
		b = (long)sa;
	}
	if ((nr == 257 || nr == 262) && b && ((char *)b)[0] == '/' && ((char *)b)[1] == 'n') b++;
	if ((nr == 2 || nr == 4 || nr == 6 || nr == 83 || nr == 87) && ((char *)a)[0] == '/' && ((char *)a)[1] == 'n') a++;

	return raw(nr, a, b, c, d, e, f);
}

#ifndef V_HELPER
long
enc_bounce(long nr, unsigned long ptrs, long a0, long a1, long a2, long a3, long a4, long a5)
{
	long a[6] = { a0, a1, a2, a3, a4, a5 };
	int  i;

	for (i = 0; i < 6; i++) if (ptrs & (1UL << i)) a[i] += (long)shm;

	return call(nr, a[0], a[1], a[2], a[3], a[4], a[5]);
}
#else
/* enclave_proxy.h's loop body, over call() */
static void __attribute__((noinline))
helper(void)
{
	volatile struct enc_nreq *q = (volatile struct enc_nreq *)(shm + ENC_REQ_OFF);
	volatile struct enc_resp *p = (volatile struct enc_resp *)(shm + ENC_RESP_OFF);
	unsigned long m = q->ptrs;
	long a[6], ret;
	int  i, bad = 0;

	for (i = 0; i < 6; i++) {
		a[i] = q->a[i];
		if (!(m & (1UL << i))) continue;
		if ((unsigned long)a[i] >= sizeof(shm)) bad = 1;
		a[i] += (long)shm;
	}
	do {
		ret = bad ? -14 : call(q->nr, a[0], a[1], a[2], a[3], a[4], a[5]);
	} while (ret == -4 && q->nr != 232);
	p->ret = ret;
	__asm__ __volatile__("" ::: "memory");
	p->seq = q->seq;
}

long
enc_bounce(long nr, unsigned long ptrs, long a0, long a1, long a2, long a3, long a4, long a5)
{
	static unsigned long seq;
	volatile struct enc_nreq *q = (volatile struct enc_nreq *)(shm + ENC_REQ_OFF);
	volatile struct enc_resp *p = (volatile struct enc_resp *)(shm + ENC_RESP_OFF);
	unsigned long s = ++seq;
	long r;

	q->nr = nr;
	q->a[0] = a0; q->a[1] = a1; q->a[2] = a2; q->a[3] = a3; q->a[4] = a4; q->a[5] = a5;
	q->ptrs = ptrs;
	q->seq  = s;
	enc_st.nbounces++;
	if (nr >= 0 && nr < ENC_NR_MAX) enc_st.by_nr[nr]++;
	helper();
	r = p->ret;

	return p->seq == s ? r : -5;
}
#endif

void
enc_exit(long status)
{
	for (;;) raw(231, status, 0, 0, 0, 0, 0);
}

#ifdef V_DIRECT
static int
inside_path(const char *p)
{
	return strncmp(p, "/nginx/conf/", 12) == 0 || strncmp(p, "/etc/", 5) == 0 || strncmp(p, "/usr/", 5) == 0
	       || strncmp(p, "/share/", 7) == 0 || strstr(p, "/zoneinfo/") != NULL;
}

/* Would enc_sys.c send this call to Linux? */
static int
leaves(long nr, long a, long b)
{
	switch (nr) {
	case 0: case 17: case 19: case 1: case 18: case 20: case 8: case 3: case 5: case 72: /* read .. fcntl on a descriptor */
		return a < 4096; /* the enclave's own files have higher descriptors */
	case 16: return a < 4096 && b == 0x5421; /* ioctl FIONBIO */
	case 2: case 4: case 6: case 83: case 87: return !inside_path((const char *)a);
	case 257: case 262: return !inside_path((const char *)b);
	case 33: case 41: case 53: case 290: case 49: case 42: case 50: case 48: case 54: case 55: case 51: case 52:
	case 43: case 288: case 45: case 44: case 213: case 291: case 233: case 232: case 281:
		return 1; /* dup2, sockets, eventfd, epoll */
	}

	return 0;
}
#endif

long __attribute__((regparm(1)))
__cos_syscall(int nr, long a, long b, long c, long d, long e, long f, long g)
{
#ifdef V_DIRECT
	if (leaves(nr, a, b)) return call(nr, a, b, c, d, e, f);
#endif
	return cos_syscall_handler(nr, a, b, c, d, e, f, g);
}

void __attribute__((used))
host_main(void)
{
	static char *argv[] = { "nginx", "-p", "/nginx", "-c", "/nginx/conf/nginx.conf", NULL };

	enc_sys_init(shm + ENC_NDATA_OFF, ENC_NDATA_LEN, raw(201 /* time */, 0, 0, 0, 0, 0, 0));
	enc_libc_init();
	enc_exit(ngx_main(5, argv));
}

__asm__(".globl _start\n_start:\n\txorl %ebp, %ebp\n\tandq $-16, %rsp\n\tcall host_main\n\tud2\n");
