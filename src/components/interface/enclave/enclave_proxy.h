/*
 * enclave_proxy.h -- the untrusted half of the nginx enclave: perform the system calls it asks
 * for. Shared byte for byte between the guest's encnginx.c and the component's check/hostrun.c.
 *
 * It knows no system call by name. The request says which arguments are offsets into the shared
 * buffer; those get the mapping's base added, and the call is issued as it stands. A call that
 * sleeps (epoll_wait) sleeps in the kernel here, as any process does, and the scheduler runs
 * something else.
 *
 * The includer provides  long enc_errand(long op, long a, long b, long c).
 */
#ifndef ENCLAVE_PROXY_H
#define ENCLAVE_PROXY_H

#include "enclave_nginx_abi.h"

static inline long
enc_sys6(long nr, const long a[6])
{
	register long r10 __asm__("r10") = a[3];
	register long r8 __asm__("r8")   = a[4];
	register long r9 __asm__("r9")   = a[5];
	long ret;

	__asm__ __volatile__("syscall"
			     : "=a"(ret)
			     : "a"(nr), "D"(a[0]), "S"(a[1]), "d"(a[2]), "r"(r10), "r"(r8), "r"(r9)
			     : "rcx", "r11", "memory");

	return ret;
}

/* Returns ENC_EXITED when nginx exits, or the error RUN or RESUME gave. */
static long
enc_proxy_run(unsigned char *map, unsigned long map_len, long epoch)
{
	volatile struct enc_nreq *q = (volatile struct enc_nreq *)(map + ENC_REQ_OFF);
	volatile struct enc_resp *p = (volatile struct enc_resp *)(map + ENC_RESP_OFF);
	long r = enc_errand(ENC_OP_RUN, ENC_PROG_NGINX, epoch, 0);

	while (r == ENC_SYSCALL) {
		unsigned long m = q->ptrs;
		long a[6], ret;
		int  i, bad = 0;

		for (i = 0; i < 6; i++) {
			a[i] = q->a[i];
			if (!(m & (1UL << i))) continue;
			if ((unsigned long)a[i] >= map_len) bad = 1;
			a[i] += (long)map;
		}
		do {
			ret = bad ? -14 /* -EFAULT */ : enc_sys6(q->nr, a);
		} while (ret == -4 /* -EINTR */ && q->nr != 232 /* epoll_wait: nginx handles it */);
		p->ret = ret;
		__asm__ __volatile__("" ::: "memory");
		p->seq = q->seq;
		r = enc_errand(ENC_OP_RESUME, 0, 0, 0);
	}

	return r;
}

#endif /* ENCLAVE_PROXY_H */
