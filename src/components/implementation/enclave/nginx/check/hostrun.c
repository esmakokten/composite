/*
 * hostrun.c -- the whole enclave as one Linux process: enclave.c, enc_sys.c, nginx, OpenSSL and
 * the component's musl, with the errand replaced by a function call. The guest process's loop
 * (enclave_proxy.h) is the real one. It finds everything but the crossing itself: missing system
 * calls, libc and thread-pointer faults, stack and heap sizes. Freestanding: the only libc in
 * the binary is the enclave's, so this file makes its own system calls.
 *
 * Paths: run under a mount namespace or with /nginx/html and /nginx/logs present (run.sh).
 */
extern unsigned long enclave_op(unsigned long op, unsigned long a, unsigned long b, unsigned long c);
extern void enc_host_attach(void *buf, unsigned long len);

static long
enc_errand(long op, long a, long b, long c)
{
	return (long)enclave_op((unsigned long)op, (unsigned long)a, (unsigned long)b, (unsigned long)c);
}
#include "enclave_proxy.h"

static unsigned char shm[2 << 20] __attribute__((aligned(4096)));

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
