/*
 * enc_libc.c -- the few libc functions that musl implements through the thread pointer (%fs:0).
 * This component's vCPU thread arrives by errand with the host's FS base, which points at no
 * musl thread block, so those functions would fault. errno itself is already a plain static in
 * this tree. mk-nginx.sh lists every remaining %fs reference in the linked component.
 */
#include <errno.h>
#include <stdio.h>
#include <locale.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

/* nginx copies the text of every errno at start; OpenSSL prints them in errors. */
static const char *
etext(int e)
{
	switch (e) {
	case 0:            return "Success";
	case EPERM:        return "Operation not permitted";
	case ENOENT:       return "No such file or directory";
	case EIO:          return "I/O error";
	case EBADF:        return "Bad file descriptor";
	case EAGAIN:       return "Resource temporarily unavailable";
	case ENOMEM:       return "Out of memory";
	case EACCES:       return "Permission denied";
	case EEXIST:       return "File exists";
	case EINVAL:       return "Invalid argument";
	case EMFILE:       return "Too many open files";
	case EPIPE:        return "Broken pipe";
	case EROFS:        return "Read-only file system";
	case ENOSYS:       return "Function not implemented";
	case EADDRINUSE:   return "Address in use";
	case ECONNRESET:   return "Connection reset by peer";
	case ETIMEDOUT:    return "Operation timed out";
	default:           return "Error";
	}
}

char *
strerror(int e)
{
	return (char *)etext(e);
}

int
strerror_r(int e, char *buf, size_t n)
{
	const char *s = etext(e);

	if (!n) return ERANGE;
	strncpy(buf, s, n - 1);
	buf[n - 1] = 0;

	return 0;
}

/* AVX-512 state is not saved by the kernel's errand path, and vzeroall does not clear ZMM16-31:
 * OpenSSL is told not to use it (its own override, read in OPENSSL_cpuid_setup). Everything else
 * nginx looks up in its environment is absent. */
char *
getenv(const char *name)
{
	if (strcmp(name, "OPENSSL_ia32cap") == 0) return ":~0xd0230000"; /* leaf 7 EBX: F, DQ, IFMA, CD, BW, VL */

	return NULL;
}

char *secure_getenv(const char *name) { return getenv(name); }

/*
 * musl's clock_gettime looks for a vDSO through the auxiliary vector, which a component has not
 * got; these go straight to the layer's TSC clock.
 */
long cos_syscall_handler(int nr, long a, long b, long c, long d, long e, long f, long g);

int
clock_gettime(clockid_t clk, struct timespec *ts)
{
	return (int)cos_syscall_handler(SYS_clock_gettime, (long)clk, (long)ts, 0, 0, 0, 0, 0);
}

int
gettimeofday(struct timeval *restrict tv, void *restrict tz)
{
	return (int)cos_syscall_handler(SYS_gettimeofday, (long)tv, 0, 0, 0, 0, 0, 0);
}

time_t
time(time_t *t)
{
	return (time_t)cos_syscall_handler(SYS_time, (long)t, 0, 0, 0, 0, 0, 0);
}

/*
 * What musl's __init_libc would do that nginx needs: an environment (empty; nginx walks it at
 * start). The rest of it sets the stack canary and TLS through %fs, so it is not called.
 */
void
enc_libc_init(void)
{
	static char *none[] = { NULL };

	environ = none;
}

/* No auxiliary vector in a component: every query answers "absent". */
unsigned long getauxval(unsigned long item) { return 0; }

/*
 * strftime takes its locale from the thread block. mk-nginx.sh renames nginx's calls to this one,
 * which names the C locale (musl's own strftime.o defines both, so it cannot be overridden).
 */
extern const struct __locale_struct __c_locale; /* musl, src/locale/c_locale.c */
size_t strftime_l(char *restrict s, size_t n, const char *restrict f, const struct tm *restrict tm, locale_t loc);

size_t
enc_strftime(char *restrict s, size_t n, const char *restrict f, const struct tm *restrict tm)
{
	return strftime_l(s, n, f, tm, (locale_t)&__c_locale);
}
