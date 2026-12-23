/*
 * iago.c -- enc_sys.c against a kernel that lies. enc_bounce is replaced by a table of answers:
 * for each case the "kernel" writes what it likes into the shared buffer and returns what it
 * likes; the case states what nginx must see. No enclave, no errand: only the checks.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include "enc_int.h"

long cos_syscall_handler(int nr, long a, long b, long c, long d, long e, long f, long g);
#define SYS(nr, a, b, c, d, e, f) cos_syscall_handler((nr), (long)(a), (long)(b), (long)(c), (long)(d), (long)(e), (long)(f), 0)

static unsigned char shared[ENC_NDATA_LEN];
static long        (*kern)(long nr, unsigned long ptrs, long *a);
static long          nseen, last_nr, last_a[6];
static unsigned long last_ptrs;
static int           nfail, npass;

long
enc_bounce(long nr, unsigned long ptrs, long a0, long a1, long a2, long a3, long a4, long a5)
{
	long a[6] = { a0, a1, a2, a3, a4, a5 };
	int  i;

	nseen++;
	last_nr = nr; last_ptrs = ptrs;
	memcpy(last_a, a, sizeof(a));
	for (i = 0; i < 6; i++) { /* every pointer argument must be an offset inside the shared data area */
		if (!(ptrs & (1UL << i))) continue;
		if (a[i] < ENC_NDATA_OFF || a[i] >= ENC_NDATA_OFF + ENC_NDATA_LEN) { printf("FAIL offset outside the buffer, nr %ld\n", nr); nfail++; }
	}
	return kern(nr, ptrs, a);
}

void enc_exit(long st) { (void)st; for (;;) ; }
const struct enc_file enc_files[] = { { "/nginx/conf/nginx.conf", (const unsigned char *)"daemon off;\n", 12 } };
const int enc_nfiles = 1;

static void
ok(const char *what, int cond)
{
	if (cond) npass++; else nfail++;
	printf("%s %s\n", cond ? "ok  " : "FAIL", what);
}

static long ret; /* what the kernel answers */
static long k_ret(long nr, unsigned long p, long *a) { return ret; }
static long k_fill(long nr, unsigned long p, long *a) { memset(shared, 0x41, sizeof(shared)); return ret; }

static struct epoll_event kev[4];
static long
k_ev(long nr, unsigned long p, long *a)
{
	memcpy(shared, kev, sizeof(kev));
	return ret;
}

static long
k_acc(long nr, unsigned long p, long *a)
{
	unsigned int huge = 100000;

	if (p & 4) memcpy(shared + 256, &huge, 4);
	return ret;
}

/* one byte more than nginx's buffer holds, but within the layer's own 256 */
static long
k_name(long nr, unsigned long p, long *a)
{
	unsigned int n = sizeof(struct sockaddr) + 1;

	if (p & 4) memcpy(shared + 256, &n, 4);
	return ret;
}

static struct stat kst;
static long k_stat(long nr, unsigned long p, long *a) { memcpy(shared + 4096, &kst, sizeof(kst)); return ret; }

int
main(void)
{
	unsigned char buf[64 + 16], big[256];
	struct epoll_event ev, out[4];
	struct stat st;
	struct iovec v[2];
	struct sockaddr sa;
	socklen_t sl;
	long lfd, ep, c, before, rej;
	int i, x = 0;

	enc_sys_init(shared, sizeof(shared), 1000);

	kern = k_ret;
	ret = 5;  lfd = SYS(SYS_socket, AF_INET, SOCK_STREAM, 0, 0, 0, 0);
	ret = 6;  ep  = SYS(SYS_epoll_create, 1, 0, 0, 0, 0, 0);
	ok("honest descriptors pass", lfd == 5 && ep == 6);

	/* R2: descriptors */
	ret = 5;       ok("R2 a descriptor nginx already holds is refused", SYS(SYS_socket, 2, 1, 0, 0, 0, 0) == -EIO);
	ret = 1;       ok("R2 stdout as a new descriptor is refused", SYS(SYS_openat, AT_FDCWD, "/nginx/html/a", 0, 0, 0, 0) == -EIO);
	ret = 1 << 20; ok("R2 an out-of-range descriptor is refused", SYS(SYS_socket, 2, 1, 0, 0, 0, 0) == -EIO);
	ret = -99999;  ok("R5 a value that is no errno is refused", SYS(SYS_socket, 2, 1, 0, 0, 0, 0) == -EIO);
	ret = -EMFILE; ok("R5 an honest error passes", SYS(SYS_socket, 2, 1, 0, 0, 0, 0) == -EMFILE);
	kern = k_acc; ret = 7; sl = sizeof(sa);
	ok("R4 accept4 with a 100,000-byte address length is refused", SYS(SYS_accept4, lfd, &sa, &sl, 0, 0, 0) == -EIO);
	kern = k_name; ret = 0; sl = sizeof(sa);
	ok("R4 getsockname with a length beyond nginx's buffer is refused", SYS(SYS_getsockname, lfd, &sa, &sl, 0, 0, 0) == -EIO && sl == sizeof(sa));
	kern = k_ret; ret = 7;
	c = SYS(SYS_accept4, lfd, 0, 0, 0, 0, 0);
	ok("accept4 without an address passes", c == 7);

	/* R1: byte counts, with a guard behind the buffer */
	kern = k_fill; memset(buf, 0, sizeof(buf));
	ret = 64;   ok("R1 a full read passes", SYS(SYS_read, c, buf, 64, 0, 0, 0) == 64 && buf[63] == 0x41 && buf[64] == 0);
	memset(buf, 0, sizeof(buf));
	ret = 65;   ok("R1 read one byte more than asked: refused, nothing copied", SYS(SYS_read, c, buf, 64, 0, 0, 0) == -EIO && buf[0] == 0 && buf[64] == 0);
	ret = 1L << 40; ok("R1 pread64 with a huge count: refused", SYS(SYS_pread64, c, buf, 64, 0, 0, 0) == -EIO && buf[0] == 0);
	ret = 65;   ok("R1 recvfrom one byte more: refused", SYS(SYS_recvfrom, c, buf, 64, 0, 0, 0) == -EIO && buf[0] == 0);
	v[0].iov_base = big; v[0].iov_len = 10; v[1].iov_base = big + 20; v[1].iov_len = 10; memset(big, 0, sizeof(big));
	ret = 15;   ok("readv scatters a short read", SYS(SYS_readv, c, v, 2, 0, 0, 0) == 15 && big[9] == 0x41 && big[10] == 0 && big[24] == 0x41 && big[25] == 0);
	ret = 21;   ok("R1 readv more than asked: refused", SYS(SYS_readv, c, v, 2, 0, 0, 0) == -EIO);
	kern = k_ret;
	ret = 65;   ok("R1 write claims more than given: refused", SYS(SYS_write, c, buf, 64, 0, 0, 0) == -EIO);
	ret = 1;    ok("a call that answers 0 or an error answers 1: refused", SYS(SYS_listen, lfd, 5, 0, 0, 0, 0) == -EIO);

	/* R3: epoll */
	ret = 0; ev.events = EPOLLIN; ev.data.u64 = 0x1122334455667788UL;
	SYS(SYS_epoll_ctl, ep, EPOLL_CTL_ADD, c, &ev, 0, 0);
	memcpy(&out[0], shared, sizeof(out[0]));
	ok("R3 Linux is given the descriptor, not nginx's pointer", out[0].data.u64 == (unsigned long)c);
	kern = k_ev; memset(kev, 0, sizeof(kev));
	kev[0].events = EPOLLIN; kev[0].data.u64 = (unsigned long)c; ret = 1;
	ok("R3 nginx gets its pointer back", SYS(SYS_epoll_wait, ep, out, 4, 0, 0, 0) == 1 && out[0].data.u64 == 0x1122334455667788UL);
	kev[0].data.u64 = 0xdeadbeef000UL;
	ok("R3 an invented pointer is dropped", SYS(SYS_epoll_wait, ep, out, 4, 0, 0, 0) == 0);
	kev[0].data.u64 = (unsigned long)lfd;
	ok("R3 an event for an unregistered descriptor is dropped", SYS(SYS_epoll_wait, ep, out, 4, 0, 0, 0) == 0);
	kev[0].data.u64 = (unsigned long)c; kev[0].events = EPOLLPRI;
	ok("R3 an event nginx did not ask for is dropped", SYS(SYS_epoll_wait, ep, out, 4, 0, 0, 0) == 0);
	kev[0].events = EPOLLIN; ret = 5;
	ok("R1 more events than asked: refused", SYS(SYS_epoll_wait, ep, out, 4, 0, 0, 0) == -EIO);
	kern = k_ret; ret = 0; SYS(SYS_close, c, 0, 0, 0, 0, 0); kern = k_ev; ret = 1;
	ok("R3 an event for a closed descriptor is dropped (use after free)", SYS(SYS_epoll_wait, ep, out, 4, 0, 0, 0) == 0);
	ok("a closed descriptor is unusable", SYS(SYS_read, c, buf, 8, 0, 0, 0) == -EBADF);

	/* files */
	kern = k_stat; memset(&kst, 0, sizeof(kst)); kst.st_size = -1; ret = 0;
	ok("a negative file size is refused", SYS(SYS_fstat, lfd, &st, 0, 0, 0, 0) == -EIO);
	kst.st_size = 4096; ok("an honest size passes", SYS(SYS_fstat, lfd, &st, 0, 0, 0, 0) == 0 && st.st_size == 4096);
	kern = k_ret; ret = 9; before = nseen;
	c = SYS(SYS_open, "/nginx/conf/nginx.conf", 0, 0, 0, 0, 0);
	i = (int)SYS(SYS_read, c, buf, 64, 0, 0, 0);
	ok("the configuration is read inside, without Linux", c >= 4096 && i == 12 && !memcmp(buf, "daemon off;", 11) && nseen == before);
	ok("a configuration file missing from the image is not asked of Linux", SYS(SYS_open, "/nginx/conf/other.pem", 0, 0, 0, 0, 0) == -ENOENT && nseen == before);
	ok("the embedded files cannot be written", SYS(SYS_open, "/nginx/conf/key.pem", O_RDWR, 0, 0, 0, 0) != 9 && nseen == before);

	/* inside and refused */
	before = nseen;
	ok("getrandom fills from RDRAND, not Linux", SYS(SYS_getrandom, big, 32, 0, 0, 0, 0) == 32 && nseen == before);
	for (i = 0; i < 32; i++) x |= big[i];
	ok("and is not all zero", x != 0);
	ok("fork is refused inside", SYS(SYS_fork, 0, 0, 0, 0, 0, 0) == -ENOSYS && SYS(SYS_execve, 0, 0, 0, 0, 0, 0) == -ENOSYS && nseen == before);
	{
		long p = SYS(SYS_mmap, 0, 300000, 3, 0x22, -1, 0), q = SYS(SYS_mmap, 0, 4096, 3, 0x22, -1, 0);

		ok("mmap serves two disjoint regions inside", p > 0 && q >= p + 303104 && nseen == before);
		ok("munmap frees and mmap reuses", SYS(SYS_munmap, p, 300000, 0, 0, 0, 0) == 0 && SYS(SYS_mmap, 0, 4096, 3, 0x22, -1, 0) == p);
		ok("munmap outside the region is refused", SYS(SYS_munmap, 0x1000, 4096, 0, 0, 0, 0) == -EINVAL);
	}
	rej = (long)enc_st.nreject;
	printf("IAGO: %d passed, %d failed; the layer counted %ld refused answers\n", npass, nfail, rej);

	return nfail != 0;
}
