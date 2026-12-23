/* enc_int.h -- the two halves of the nginx enclave: enclave.c (errand entry, continuation) and
 * enc_sys.c (nginx's system calls). */
#ifndef ENC_INT_H
#define ENC_INT_H

#include <enclave_nginx_abi.h>

/* enclave.c: have the guest perform one call; returns its raw, unchecked answer. */
long enc_bounce(long nr, unsigned long ptrs, long a0, long a1, long a2, long a3, long a4, long a5);
void enc_exit(long status) __attribute__((noreturn));

/* enc_sys.c */
void enc_sys_init(unsigned char *data, unsigned long len, long epoch);
extern struct enc_stats enc_st;

/* enc_files.c: files that are part of the enclave's image, never read from Linux */
struct enc_file {
	const char          *path;
	const unsigned char *data;
	unsigned long        len;
};
extern const struct enc_file enc_files[];
extern const int             enc_nfiles;

#endif
