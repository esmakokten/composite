/*
 * hostrun.c -- the whole enclave as one Linux process: enclave.c, enc_sys.c, nginx, OpenSSL and
 * the component's musl, with the errand replaced by a function call. The guest process's loop
 * (enclave_proxy.h) is the real one. It finds everything but the crossing itself: missing system
 * calls, libc and thread-pointer faults, stack and heap sizes. Freestanding: the only libc in
 * the binary is the enclave's, so this file makes its own system calls.
 *
 * With -DHOST_PORT=8444 it is also the third arm of the guest measurement: the enclave's exact code
 * and copies with no crossing, beside the enclave on 8443. Changing the port in bind is something
 * the untrusted side can always do.
 *
 * Run it in a directory that has nginx/html and nginx/logs (run.sh).
 */
extern unsigned long enclave_op(unsigned long op, unsigned long a, unsigned long b, unsigned long c);
extern void enc_host_attach(void *buf, unsigned long len);

#ifndef HOST_PORT
#define HOST_PORT 8443
#endif
static unsigned char shm[2 << 20] __attribute__((aligned(4096)));

static long enc_errand(long op, long a, long b, long c);
#include "enclave_proxy.h"

/*
 * The enclave's paths are fixed at /nginx/...; here they are made relative to the working directory
 * by dropping the leading slash, so the check needs neither root nor a chroot. This side of the
 * boundary is Linux's: it may do anything to a request.
 */
static long
enc_errand(long op, long a, long b, long c)
{
	struct enc_nreq *q = (struct enc_nreq *)shm;
	long r = (long)enclave_op((unsigned long)op, (unsigned long)a, (unsigned long)b, (unsigned long)c);

	if (r == ENC_SYSCALL) {
		int i = q->nr == 257 || q->nr == 262 /* openat, newfstatat */ ? 1 : q->nr == 83 || q->nr == 87 /* mkdir, unlink */ ? 0 : -1;

		if (q->nr == 49 /* bind */) { shm[q->a[1] + 2] = HOST_PORT >> 8; shm[q->a[1] + 3] = HOST_PORT & 0xff; }
		if (i >= 0 && shm[q->a[i]] == '/' && shm[q->a[i] + 1] == 'n') q->a[i]++;
	}

#ifdef HOST_TIMING
	{ /* every 8,192 calls: cycles inside, for comparison with the component (encnginx time) */
		static char l[] = "HTIME n 8192 inside 000000000000 cycles\n";
		static unsigned long n;
		unsigned long v;
		long w[6] = { 1, (long)l, sizeof(l) - 1 };

		if (!n) enclave_op(ENC_OP_TIMING, 1, 0, 0);
		if (++n % 8192 == 0) {
			enclave_op(ENC_OP_STATS, 0x100000, 0, 0);
			v = ((struct enc_stats *)(shm + 0x100000))->t_cycles;
			for (int k = 0; k < 12; k++, v /= 10) l[31 - k] = '0' + v % 10;
			enc_sys6(1, w);
			enclave_op(ENC_OP_TIMING, 1, 0, 0);
		}
	}
#endif

	return r;
}

long cos_syscall_handler(int nr, long a, long b, long c, long d, long e, long f, long g);
long __attribute__((regparm(1)))
__cos_syscall(int nr, long a, long b, long c, long d, long e, long f, long g)
{
	return cos_syscall_handler(nr, a, b, c, d, e, f, g);
}

void __attribute__((used))
host_main(void)
{
	long r, a[6] = { 0 };

	enc_host_attach(shm, sizeof(shm));
	a[0] = 0; /* time(NULL) */
	r    = enc_sys6(201, a);
	r    = enc_proxy_run(shm, sizeof(shm), r);
	a[0] = r == ENC_EXITED ? ((struct enc_nreq *)shm)->a[0] : 100 - r;
	enc_sys6(231, a);
}

__asm__(".globl _start\n_start:\n\txorl %ebp, %ebp\n\tandq $-16, %rsp\n\tcall host_main\n\tud2\n");
