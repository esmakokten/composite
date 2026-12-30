/*
 * enc_sys.c -- nginx's system calls, on the trusted side.
 *
 * musl sends every system call to cos_syscall_handler (lib/component). This file overrides that
 * weak default and sorts each call into one of three classes:
 *
 *   inside   memory, identity, time, randomness, signals, the configuration files: answered here.
 *            Linux never sees the call.
 *   bounced  sockets, epoll, served files, the logs: the arguments are copied into the shared
 *            buffer, Linux performs the call (enc_bounce), and the answer is checked and copied in.
 *   refused  everything else, fork and exec included: -ENOSYS, counted.
 *
 * What Linux answers is untrusted (an "Iago" kernel may return anything). The rules, applied
 * before nginx sees a result:
 *   R1  a byte count is never larger than what was asked for;
 *   R2  a new descriptor is in range and is not one nginx already holds;
 *   R3  Linux is never given a pointer and never gives one back: epoll's user data is the
 *       descriptor number outside, translated to nginx's pointer from a table kept here;
 *   R4  output structures are copied in once, at their fixed size, from the shared buffer;
 *   R5  an error is a value in [-4095, -1]; anything else negative is refused.
 * A refused answer becomes -EIO and is counted in enc_st.nreject. The bytes themselves (file
 * contents, received data) are not checked: TLS covers the network, nothing covers files yet.
 *
 * One thread, one outstanding call.
 */
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <sys/uio.h>
#include <sys/utsname.h>
#include <time.h>

#include "enc_int.h"

struct enc_stats enc_st;

static unsigned char *dat;     /* the shared data area, this component's mapping */
static unsigned long  dat_len;
static long           t_epoch; /* wall clock at start, from Linux: used for HTTP dates only */
static unsigned long  t_tsc0, t_khz;

#define PTR(i) (1UL << (i))
#define OFF(o) ((long)(ENC_NDATA_OFF + (o)))
#define ARR(x) (sizeof(x) / sizeof((x)[0]))

/* A buffer of nginx's bytes on its way out of or into the enclave. ENC_NOCOPY is for measuring what
 * the copy costs (check/variants.sh); it hands Linux the enclave's own pointer. Never in a component. */
#ifndef ENC_NOCOPY
#define BUF_PTR        PTR(1)
#define BUF_ARG(b)     OFF(0)
#define COPY(to, f, n) memcpy(to, f, n)
#else
#ifndef ENC_HOST
#error "ENC_NOCOPY is a measurement variant"
#endif
#define BUF_PTR        0
#define BUF_ARG(b)     ((long)(b))
#define COPY(to, f, n) ((void)0)
#endif

/* ------------------------------------------------------------------ inside: memory */

/* musl's malloc grows brk and maps anything over 224 KB; both come from static memory. */
#define BRK_SZ    (24UL << 20)
#define MAP_PAGES 2048 /* 8 MiB */
static unsigned char brk_mem[BRK_SZ] __attribute__((aligned(4096)));
static unsigned char map_mem[MAP_PAGES * 4096UL] __attribute__((aligned(4096)));
static unsigned char map_used[MAP_PAGES];
static unsigned long brk_cur;

static long
in_brk(unsigned long want)
{
	unsigned long base = (unsigned long)brk_mem;

	if (want >= base && want <= base + BRK_SZ) brk_cur = want - base;
	enc_st.heap_brk = brk_cur;

	return (long)(base + brk_cur);
}

static long
in_mmap(unsigned long len, long flags)
{
	unsigned long np = (len + 4095) / 4096, i, run = 0;

	if (!(flags & MAP_ANONYMOUS)) return -ENODEV; /* no file mappings: callers fall back to read */
	if (flags & MAP_FIXED) return -EINVAL;
	if (np == 0 || len > MAP_PAGES * 4096UL) return np ? -ENOMEM : -EINVAL;
	for (i = 0; i < MAP_PAGES; i++) {
		run = map_used[i] ? 0 : run + 1;
		if (run < np) continue;
		i = i + 1 - np;
		memset(map_used + i, 1, np);
		memset(map_mem + i * 4096, 0, np * 4096);
		enc_st.heap_map_pages += np;
		if (enc_st.heap_map_pages > enc_st.heap_map_peak) enc_st.heap_map_peak = enc_st.heap_map_pages;
		return (long)(map_mem + i * 4096);
	}

	return -ENOMEM;
}

static long
in_munmap(unsigned long addr, unsigned long len)
{
	unsigned long base = (unsigned long)map_mem, i, first, np = (len + 4095) / 4096;

	if (addr < base || addr & 4095 || len > sizeof(map_mem) || addr - base > sizeof(map_mem) - np * 4096) return -EINVAL;
	first = (addr - base) / 4096;
	for (i = first; i < first + np; i++) {
		if (map_used[i]) enc_st.heap_map_pages--;
		map_used[i] = 0;
	}

	return 0;
}

/* ------------------------------------------------------------------ inside: time, randomness */

static inline unsigned long
rd_tsc(void)
{
	unsigned int a, d;

	__asm__ __volatile__("rdtsc" : "=a"(a), "=d"(d));

	return ((unsigned long)d << 32) | a;
}

static unsigned long
tsc_khz(void)
{
	unsigned int a = 0, b = 0, c = 0, d = 0;

	__asm__ __volatile__("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d));
	if (a >= 0x16) {
		a = 0x16; c = 0;
		__asm__ __volatile__("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d));
		if ((a & 0xffff) >= 500) return (a & 0xffff) * 1000UL; /* base frequency in MHz = the TSC's here */
	}

	return 2100000; /* the Xeon 8160 */
}

static void
now(int realtime, long *s, long *ns)
{
	unsigned long dt = rd_tsc() - t_tsc0;
	unsigned long ms = dt / t_khz, rem = dt % t_khz;

	*s  = (long)(ms / 1000) + (realtime ? t_epoch : 1);
	*ns = (long)((ms % 1000) * 1000000 + rem * 1000000 / t_khz);
}

static long
in_getrandom(unsigned char *p, unsigned long n)
{
	unsigned long i, v, got = 0;
	unsigned char ok;
	int tries;

	while (got < n) {
		for (tries = 0, ok = 0; tries < 100 && !ok; tries++) __asm__ __volatile__("rdrand %0; setc %1" : "=r"(v), "=qm"(ok) : : "cc");
		if (!ok) return -EIO; /* never fall back to Linux for randomness */
		for (i = 0; i < 8 && got < n; i++, got++) p[got] = (unsigned char)(v >> (8 * i));
	}

	return (long)n;
}

/* ------------------------------------------------------------------ descriptors */

#define NFD     1024
#define IN_BASE 4096 /* descriptors of files inside the enclave start here */
#define NIN     16

static struct fdent {
	unsigned char open;   /* nginx holds it */
	unsigned char ep_reg; /* registered with an epoll instance */
	int           ep_fd;
	unsigned int  ep_mask;
	unsigned long ep_data; /* what nginx asked epoll to hand back: a pointer */
} fds[NFD];

static struct infd {
	const struct enc_file *f; /* NULL: free */
	unsigned long          pos;
} infds[NIN];

static long
reject(long nr)
{
	enc_st.nreject++;
	enc_st.last_reject_nr = (unsigned long)nr;

	return -EIO;
}

static inline int
is_err(long r)
{
	return r < 0 && r >= -4095;
}

static int
fd_ok(long fd)
{
	return fd >= 0 && fd < NFD && fds[fd].open;
}

/* R2 */
static long
fd_new(long nr, long r)
{
	if (is_err(r)) return r;
	if (r < 0 || r >= NFD || fds[r].open) return reject(nr);
	memset(&fds[r], 0, sizeof(fds[r]));
	fds[r].open = 1;

	return r;
}

/* R1, R5 */
static long
cnt_ok(long nr, long r, unsigned long asked)
{
	if (is_err(r)) return r;
	if (r < 0 || (unsigned long)r > asked) return reject(nr);

	return r;
}

static long
zero_ok(long nr, long r)
{
	return (r == 0 || is_err(r)) ? r : reject(nr);
}

/* A path into the shared buffer at offset o; its length with the NUL, or 0 if too long. */
static unsigned long
put_path(unsigned long o, const char *p)
{
	unsigned long n = strnlen(p, 4096) + 1;

	if (n > 4096) return 0;
	memcpy(dat + o, p, n);

	return n;
}

/* ------------------------------------------------------------------ inside: configuration files */

/* Every path under this prefix is the enclave's own: absent from the image means absent. */
static const char in_prefix[] = "/nginx/conf/";

static int
in_path(const char *p)
{
	return strncmp(p, in_prefix, sizeof(in_prefix) - 1) == 0 || strncmp(p, "/etc/", 5) == 0
	       || strncmp(p, "/usr/", 5) == 0 || strncmp(p, "/share/", 7) == 0 || strstr(p, "/zoneinfo/") != NULL;
}

static const struct enc_file *
in_find(const char *p)
{
	int i;

	for (i = 0; i < enc_nfiles; i++) {
		if (strcmp(enc_files[i].path, p) == 0) return &enc_files[i];
	}

	return NULL;
}

static struct infd *
in_fd(long fd)
{
	if (fd < IN_BASE || fd >= IN_BASE + NIN || !infds[fd - IN_BASE].f) return NULL;

	return &infds[fd - IN_BASE];
}

static long
in_open(const char *p, long flags)
{
	const struct enc_file *f = in_find(p);
	int i;

	if (!f) return -ENOENT;
	if ((flags & O_ACCMODE) != O_RDONLY) return -EROFS;
	for (i = 0; i < NIN; i++) {
		if (infds[i].f) continue;
		infds[i].f   = f;
		infds[i].pos = 0;
		return IN_BASE + i;
	}

	return -EMFILE;
}

static void
in_stat(const struct enc_file *f, struct stat *st)
{
	memset(st, 0, sizeof(*st));
	st->st_mode    = S_IFREG | 0400;
	st->st_nlink   = 1;
	st->st_ino     = (ino_t)(f - enc_files) + 1;
	st->st_size    = (off_t)f->len;
	st->st_blksize = 4096;
}

static long
in_pread(const struct enc_file *f, unsigned char *b, unsigned long n, unsigned long pos)
{
	if (pos >= f->len) return 0;
	if (n > f->len - pos) n = f->len - pos;
	memcpy(b, f->data + pos, n);

	return (long)n;
}

/* ------------------------------------------------------------------ bounced: bytes */

static long
b_read(long nr, long fd, void *buf, unsigned long n, long pos)
{
	long r;

	if (!fd_ok(fd)) return -EBADF;
	if (n > dat_len) n = dat_len;
	r = cnt_ok(nr, enc_bounce(nr, BUF_PTR, fd, BUF_ARG(buf), (long)n, pos, 0, 0), n);
	if (r > 0) COPY(buf, dat, (unsigned long)r);

	return r;
}

static long
b_write(long nr, long fd, const void *buf, unsigned long n, long pos)
{
	if (!fd_ok(fd)) return -EBADF;
	if (n > dat_len) n = dat_len; /* a short write: the caller continues */
	COPY(dat, buf, n);

	return cnt_ok(nr, enc_bounce(nr, BUF_PTR, fd, BUF_ARG(buf), (long)n, pos, 0, 0), n);
}

/* readv and writev become one read or write of the gathered bytes. */
static long
b_readv(long fd, const struct iovec *v, long cnt)
{
	struct infd  *in = in_fd(fd);
	unsigned long tot = 0, off = 0, k;
	long          i, r;

	if (cnt < 0 || cnt > 1024) return -EINVAL;
	if (in) {
		for (i = 0; i < cnt; i++) {
			r = in_pread(in->f, v[i].iov_base, v[i].iov_len, in->pos);
			in->pos += (unsigned long)r;
			off += (unsigned long)r;
			if ((unsigned long)r < v[i].iov_len) break;
		}
		return (long)off;
	}
	if (!fd_ok(fd)) return -EBADF;
	for (i = 0; i < cnt; i++) {
		if (v[i].iov_len > dat_len - tot) { tot = dat_len; break; }
		tot += v[i].iov_len;
	}
	r = cnt_ok(SYS_read, enc_bounce(SYS_read, PTR(1), fd, OFF(0), (long)tot, 0, 0, 0), tot);
	for (i = 0; r > 0 && i < cnt && off < (unsigned long)r; i++) {
		k = v[i].iov_len;
		if (k > (unsigned long)r - off) k = (unsigned long)r - off;
		memcpy(v[i].iov_base, dat + off, k);
		off += k;
	}

	return r;
}

static long
b_writev(long fd, const struct iovec *v, long cnt)
{
	unsigned long tot = 0, k;
	long          i;

	if (cnt < 0 || cnt > 1024) return -EINVAL;
	if (!fd_ok(fd)) return -EBADF;
	for (i = 0; i < cnt && tot < dat_len; i++) {
		k = v[i].iov_len;
		if (k > dat_len - tot) k = dat_len - tot;
		memcpy(dat + tot, v[i].iov_base, k);
		tot += k;
	}

	return cnt_ok(SYS_write, enc_bounce(SYS_write, PTR(1), fd, OFF(0), (long)tot, 0, 0, 0), tot);
}

/* ------------------------------------------------------------------ bounced: files */

static long
b_openat(const char *path, long flags, long mode)
{
	if (in_path(path)) return in_open(path, flags);
	if (!put_path(0, path)) return -ENAMETOOLONG;

	return fd_new(SYS_openat, enc_bounce(SYS_openat, PTR(1), AT_FDCWD, OFF(0), flags, mode, 0, 0));
}

/* fstat (path NULL) and the path forms, all through newfstatat. */
static long
b_stat(long fd, const char *path, struct stat *st, long flags)
{
	const long  so = 4096;
	struct stat k;
	long        r;

	if (!path) {
		if (!fd_ok(fd)) return -EBADF;
		r = zero_ok(SYS_fstat, enc_bounce(SYS_fstat, PTR(1), fd, OFF(so), 0, 0, 0, 0));
	} else {
		if (!put_path(0, path)) return -ENAMETOOLONG;
		r = zero_ok(SYS_newfstatat, enc_bounce(SYS_newfstatat, PTR(1) | PTR(2), AT_FDCWD, OFF(0), OFF(so), flags, 0, 0));
	}
	if (r) return r;
	memcpy(&k, dat + so, sizeof(k)); /* R4: one copy, then only the copy is looked at */
	if (k.st_size < 0) return reject(SYS_fstat);
	*st = k;

	return 0;
}

static long
do_stat(const char *path, struct stat *st, long flags)
{
	const struct enc_file *f;

	if (!in_path(path)) return b_stat(-1, path, st, flags);
	if (!(f = in_find(path))) return -ENOENT;
	in_stat(f, st);

	return 0;
}

static long
b_path1(long nr, const char *path, long a1)
{
	if (in_path(path)) return -EROFS;
	if (!put_path(0, path)) return -ENAMETOOLONG;

	return zero_ok(nr, enc_bounce(nr, PTR(0), OFF(0), a1, 0, 0, 0, 0));
}

/* ------------------------------------------------------------------ bounced: sockets */

/* A call that takes a structure of n bytes in argument `arg` and answers 0. */
static long
b_struct_in(long nr, long fd, const void *s, unsigned long n, unsigned long max, long a[6], int arg)
{
	if (!fd_ok(fd)) return -EBADF;
	if (!s || n > max) return -EINVAL;
	memcpy(dat, s, n);
	a[arg] = OFF(0);

	return zero_ok(nr, enc_bounce(nr, PTR(arg), fd, a[1], a[2], a[3], a[4], a[5]));
}

/* An output structure with an in-out length: (value at argument vi, length at argument vi + 1).
 * A length beyond nginx's buffer is refused: Linux reports one only for addresses nginx never uses. */
static long
b_struct_out(long nr, long fd, void *v, socklen_t *len, long a[6], int vi)
{
	socklen_t cap, got;
	long      r;

	if (!fd_ok(fd)) return -EBADF;
	if (v && len) {
		cap = *len > 256 ? 256 : *len;
		memset(dat, 0, 256);
		memcpy(dat + 256, &cap, sizeof(cap));
		a[vi]     = OFF(0);
		a[vi + 1] = OFF(256);
		r = enc_bounce(nr, PTR(vi) | PTR(vi + 1), fd, a[1], a[2], a[3], a[4], a[5]);
	} else {
		cap = 0;
		a[vi] = a[vi + 1] = 0;
		r = enc_bounce(nr, 0, fd, a[1], a[2], a[3], a[4], a[5]);
	}
	if (is_err(r)) return r;
	if (r < 0) return reject(nr);
	if (cap) {
		memcpy(&got, dat + 256, sizeof(got));
		if (got > cap) return reject(nr); /* nginx copies `len` bytes of its own buffer afterwards */
		memcpy(v, dat, got);
		*len = got;
	}

	return r;
}

static long
b_recvfrom(long fd, void *buf, unsigned long n, long flags, void *sa)
{
	long r;

	if (!fd_ok(fd)) return -EBADF;
	if (sa) return -EINVAL; /* datagram sockets are not used */
	if (n > dat_len) n = dat_len;
	r = cnt_ok(SYS_recvfrom, enc_bounce(SYS_recvfrom, BUF_PTR, fd, BUF_ARG(buf), (long)n, flags & ~MSG_TRUNC, 0, 0), n);
	if (r > 0) COPY(buf, dat, (unsigned long)r);

	return r;
}

static long
b_sendto(long fd, const void *buf, unsigned long n, long flags, const void *sa)
{
	if (!fd_ok(fd)) return -EBADF;
	if (sa) return -EINVAL;
	if (n > dat_len) n = dat_len;
	COPY(dat, buf, n);

	return cnt_ok(SYS_sendto, enc_bounce(SYS_sendto, BUF_PTR, fd, BUF_ARG(buf), (long)n, flags, 0, 0), n);
}

static long
b_socketpair(long d, long t, long p, int sv[2])
{
	int  k[2];
	long r = zero_ok(SYS_socketpair, enc_bounce(SYS_socketpair, PTR(3), d, t, p, OFF(0), 0, 0));

	if (r) return r;
	memcpy(k, dat, sizeof(k));
	if (k[0] == k[1] || k[0] < 0 || k[1] < 0) return reject(SYS_socketpair);
	if (fd_new(SYS_socketpair, k[0]) < 0) return -EIO;
	if (fd_new(SYS_socketpair, k[1]) < 0) { fds[k[0]].open = 0; return -EIO; }
	sv[0] = k[0];
	sv[1] = k[1];

	return 0;
}

static long
b_close(long fd)
{
	struct infd *in = in_fd(fd);

	if (in) { in->f = NULL; return 0; }
	if (!fd_ok(fd)) return -EBADF;
	memset(&fds[fd], 0, sizeof(fds[fd])); /* gone from nginx's view whatever Linux answers */

	return zero_ok(SYS_close, enc_bounce(SYS_close, 0, fd, 0, 0, 0, 0, 0));
}

/* ------------------------------------------------------------------ bounced: epoll (R3) */

static long
b_epoll_ctl(long ep, long op, long fd, struct epoll_event *ev)
{
	struct epoll_event k;
	struct fdent      *e;
	long               r;

	if (!fd_ok(ep) || !fd_ok(fd)) return -EBADF;
	e = &fds[fd];
	if (e->ep_reg && e->ep_fd != ep) return -EINVAL; /* one instance per descriptor is all nginx uses */
	memset(&k, 0, sizeof(k));
	if (op != EPOLL_CTL_DEL) {
		if (!ev) return -EFAULT;
		k.events   = ev->events;
		k.data.u64 = (unsigned long)fd;
	}
	memcpy(dat, &k, sizeof(k));
	r = zero_ok(SYS_epoll_ctl, enc_bounce(SYS_epoll_ctl, PTR(3), ep, op, fd, OFF(0), 0, 0));
	if (r) return r;
	e->ep_reg = op != EPOLL_CTL_DEL;
	if (e->ep_reg) {
		e->ep_fd   = (int)ep;
		e->ep_mask = ev->events | EPOLLERR | EPOLLHUP;
		e->ep_data = ev->data.u64;
	}

	return 0;
}

static long
b_epoll_wait(long ep, struct epoll_event *evs, long max, long timeout)
{
	struct epoll_event k;
	struct fdent      *e;
	long               r, i, n = 0;

	if (!fd_ok(ep)) return -EBADF;
	if (max <= 0) return -EINVAL;
	if ((unsigned long)max > dat_len / sizeof(k)) max = (long)(dat_len / sizeof(k));
	r = cnt_ok(SYS_epoll_wait, enc_bounce(SYS_epoll_wait, PTR(1), ep, OFF(0), max, timeout, 0, 0), (unsigned long)max);
	for (i = 0; i < r; i++) {
		memcpy(&k, dat + (unsigned long)i * sizeof(k), sizeof(k));
		if (k.data.u64 >= NFD) { reject(SYS_epoll_wait); continue; }
		e = &fds[k.data.u64];
		k.events &= e->ep_mask;
		if (!e->open || !e->ep_reg || e->ep_fd != ep || !k.events) { reject(SYS_epoll_wait); continue; }
		evs[n].events   = k.events;
		evs[n].data.u64 = e->ep_data; /* nginx's pointer, from our own table */
		n++;
	}

	return r < 0 ? r : n;
}

/* ------------------------------------------------------------------ the dispatcher */

static long
in_uname(struct utsname *u)
{
	memset(u, 0, sizeof(*u));
	strcpy(u->sysname, "Linux"); /* what nginx parses: 5.15 enables what it was configured with */
	strcpy(u->nodename, "enclave");
	strcpy(u->release, "5.15.0");
	strcpy(u->version, "composite");
	strcpy(u->machine, "x86_64");

	return 0;
}

static long
refuse(long nr)
{
	enc_st.nrefused++;
	enc_st.last_refused_nr = (unsigned long)nr;

	return -ENOSYS;
}

static long
enc_sys(long nr, long a, long b, long c, long d, long e, long f)
{
	long args[6] = { a, b, c, d, e, f };
	struct infd *in;
	long s, ns;

	switch (nr) {
	/* ---- inside ---- */
	case SYS_brk:      return in_brk((unsigned long)a);
	case SYS_mmap:     return in_mmap((unsigned long)b, d);
	case SYS_munmap:   return in_munmap((unsigned long)a, (unsigned long)b);
	case SYS_mremap:   return -ENOMEM; /* realloc then allocates and copies */
	case SYS_mprotect: case SYS_madvise: return 0;
	case SYS_getpid:   case SYS_gettid: case SYS_set_tid_address: return 100;
	case SYS_getppid:  return 1;
	case SYS_getuid:   case SYS_geteuid: case SYS_getgid: case SYS_getegid: return 1000; /* not root: no user switch */
	case SYS_uname:    return in_uname((struct utsname *)a);
	case SYS_rt_sigaction: case SYS_rt_sigprocmask: case SYS_sigaltstack: return 0; /* no signal ever arrives */
	case SYS_setitimer: case SYS_prctl: case SYS_sched_yield: case SYS_set_robust_list: return 0;
	case SYS_sched_setaffinity: case SYS_setpriority: return 0;
	case SYS_umask:    return 022;
	case SYS_futex:
		/* One thread: there is nobody to wake and nobody who would wake us. */
		return (b & 0x7f) == 1 /* FUTEX_WAKE */ ? 0 : refuse(nr);
	case SYS_sched_getaffinity:
		if ((unsigned long)b < 8) return -EINVAL;
		*(unsigned long *)c = 1;
		return 8;
	case SYS_getrlimit: case SYS_prlimit64: {
		struct rlimit *rl = (struct rlimit *)(nr == SYS_getrlimit ? b : d);

		if (nr == SYS_prlimit64 && c) return -EPERM;
		if (rl) rl->rlim_cur = rl->rlim_max = NFD;
		return 0;
	}
	case SYS_clock_gettime:
		now(a == CLOCK_REALTIME || a == 5 /* _COARSE */, &s, &ns);
		((struct timespec *)b)->tv_sec  = s;
		((struct timespec *)b)->tv_nsec = ns;
		return 0;
	case SYS_gettimeofday:
		now(1, &s, &ns);
		if (a) { ((struct timeval *)a)->tv_sec = s; ((struct timeval *)a)->tv_usec = ns / 1000; }
		return 0;
	case SYS_time:
		now(1, &s, &ns);
		if (a) *(long *)a = s;
		return s;
	case SYS_getrandom: return in_getrandom((unsigned char *)a, (unsigned long)b);
	case SYS_exit: case SYS_exit_group: enc_exit(a);

	/* ---- bytes and files: inside for the enclave's own files, else bounced ---- */
	case SYS_read:
		if ((in = in_fd(a))) {
			s = in_pread(in->f, (unsigned char *)b, (unsigned long)c, in->pos);
			in->pos += (unsigned long)s;
			return s;
		}
		return b_read(nr, a, (void *)b, (unsigned long)c, 0);
	case SYS_pread64:
		if ((in = in_fd(a))) return in_pread(in->f, (unsigned char *)b, (unsigned long)c, (unsigned long)d);
		return b_read(nr, a, (void *)b, (unsigned long)c, d);
	case SYS_readv:    return b_readv(a, (const struct iovec *)b, c);
	case SYS_write:    return b_write(nr, a, (const void *)b, (unsigned long)c, 0);
	case SYS_pwrite64: return b_write(nr, a, (const void *)b, (unsigned long)c, d);
	case SYS_writev:   return b_writev(a, (const struct iovec *)b, c);
	case SYS_lseek:
		if ((in = in_fd(a))) {
			s = b + (c == 1 ? (long)in->pos : c == 2 ? (long)in->f->len : 0);
			if (s < 0) return -EINVAL;
			in->pos = (unsigned long)s;
			return s;
		}
		if (!fd_ok(a)) return -EBADF;
		s = enc_bounce(nr, 0, a, b, c, 0, 0, 0);
		return s >= 0 || is_err(s) ? s : reject(nr);
	case SYS_open:     return b_openat((const char *)a, b, c);
	case SYS_openat:   return a == AT_FDCWD || *(const char *)b == '/' ? b_openat((const char *)b, c, d) : refuse(nr);
	case SYS_close:    return b_close(a);
	case SYS_fstat:
		if ((in = in_fd(a))) { in_stat(in->f, (struct stat *)b); return 0; }
		return b_stat(a, NULL, (struct stat *)b, 0);
	case SYS_stat:     return do_stat((const char *)a, (struct stat *)b, 0);
	case SYS_lstat:    return do_stat((const char *)a, (struct stat *)b, AT_SYMLINK_NOFOLLOW);
	case SYS_newfstatat:
		return a == AT_FDCWD || *(const char *)b == '/' ? do_stat((const char *)b, (struct stat *)c, d) : refuse(nr);
	case SYS_mkdir:    return b_path1(nr, (const char *)a, b);
	case SYS_unlink:   return b_path1(nr, (const char *)a, 0);
	case SYS_dup2: /* nginx points stderr at its error log; both stay Linux descriptors */
		if (!fd_ok(a) || b < 0 || b > 2) return -EBADF;
		s = enc_bounce(nr, 0, a, b, 0, 0, 0, 0);
		return s == b || is_err(s) ? s : reject(nr);
	case SYS_fcntl:
		if (in_fd(a)) return 0;
		if (!fd_ok(a)) return -EBADF;
		if (b != F_GETFD && b != F_SETFD && b != F_GETFL && b != F_SETFL) return refuse(nr); /* no pointers */
		s = enc_bounce(nr, 0, a, b, c, 0, 0, 0);
		return s >= 0 || is_err(s) ? s : reject(nr);
	case SYS_ioctl:
		if (in_fd(a)) return -ENOTTY;
		if (b != FIONBIO) return -ENOTTY; /* stdio asks whether a descriptor is a terminal: no */
		return b_struct_in(nr, a, (const void *)c, sizeof(int), sizeof(int), args, 2);

	/* ---- sockets ---- */
	case SYS_socket:     return fd_new(nr, enc_bounce(nr, 0, a, b, c, 0, 0, 0));
	case SYS_socketpair: return b_socketpair(a, b, c, (int *)d);
	case SYS_eventfd2:   return fd_new(nr, enc_bounce(nr, 0, a, b, 0, 0, 0, 0));
	case SYS_bind: case SYS_connect:
		return b_struct_in(nr, a, (const void *)b, (unsigned long)c, 128, args, 1);
	case SYS_listen: case SYS_shutdown:
		return fd_ok(a) ? zero_ok(nr, enc_bounce(nr, 0, a, b, 0, 0, 0, 0)) : -EBADF;
	case SYS_setsockopt: return b_struct_in(nr, a, (const void *)d, (unsigned long)e, 256, args, 3);
	case SYS_getsockopt: return zero_ok(nr, b_struct_out(nr, a, (void *)d, (socklen_t *)e, args, 3));
	case SYS_getsockname: case SYS_getpeername:
		return zero_ok(nr, b_struct_out(nr, a, (void *)b, (socklen_t *)c, args, 1));
	case SYS_accept: case SYS_accept4:
		return fd_new(nr, b_struct_out(nr, a, (void *)b, (socklen_t *)c, args, 1));
	case SYS_recvfrom:   return b_recvfrom(a, (void *)b, (unsigned long)c, d, (void *)e);
	case SYS_sendto:     return b_sendto(a, (const void *)b, (unsigned long)c, d, (const void *)e);

	/* ---- epoll ---- */
	case SYS_epoll_create:  return fd_new(nr, enc_bounce(nr, 0, a, 0, 0, 0, 0, 0));
	case SYS_epoll_create1: return fd_new(nr, enc_bounce(nr, 0, a, 0, 0, 0, 0, 0));
	case SYS_epoll_ctl:     return b_epoll_ctl(a, b, c, (struct epoll_event *)d);
	case SYS_epoll_wait:    return b_epoll_wait(a, (struct epoll_event *)b, c, d);
	case SYS_epoll_pwait:   return e ? refuse(nr) : b_epoll_wait(a, (struct epoll_event *)b, c, d);

	default: return refuse(nr); /* fork, clone, execve, kill, sendfile, io_*: nginx runs without them */
	}
}

/* Overrides lib/component's weak handler, which asserts. */
long
cos_syscall_handler(int nr, long a, long b, long c, long d, long e, long f, long g)
{
	unsigned long before = enc_st.nbounces, ref = enc_st.nrefused;
	long r = enc_sys(nr, a, b, c, d, e, f);

	if (enc_st.nbounces == before && enc_st.nrefused == ref) enc_st.nlocal++;

	return r;
}

void
enc_sys_init(unsigned char *data, unsigned long len, long epoch)
{
	memset(&enc_st, 0, sizeof(enc_st));
	memset(fds, 0, sizeof(fds));
	memset(infds, 0, sizeof(infds));
	memset(map_used, 0, sizeof(map_used));
	fds[0].open = fds[1].open = fds[2].open = 1; /* the guest process's stdio */
	brk_cur = 0;
	dat     = data;
	dat_len = len;
	t_epoch = epoch;
	t_khz   = tsc_khz();
	t_tsc0  = rd_tsc();
}
