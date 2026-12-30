/*
 * enclave_nginx_abi.h -- what the nginx enclave (w12) adds to the bounce ABI (enclave_abi.h).
 * Shared byte for byte between src/components/interface/enclave/ and cos-vmimg/programs/.
 *
 * The mechanism is w9's: the enclave writes a request record, returns from the errand with
 * ENC_SYSCALL, the guest process performs the call and re-invokes with RESUME. Three additions:
 *
 *   1. The request names its own pointer arguments (`ptrs`). The guest process therefore needs
 *      no knowledge of individual system calls: it adds its mapping's base to the arguments
 *      whose bit is set and issues the call. All per-call knowledge is on the trusted side.
 *   2. ENC_PROG_NGINX: RUN starts nginx's main(); `b` carries the guest's wall-clock seconds.
 *   3. ENC_OP_STATS: counters copied out at an offset.
 */
#ifndef ENCLAVE_NGINX_ABI_H
#define ENCLAVE_NGINX_ABI_H

#include "enclave_abi.h"

#define ENC_PROG_NGINX 16 /* RUN(ENC_PROG_NGINX, epoch seconds) */
#define ENC_OP_STATS   8  /* (off): struct enc_stats at off -> 0 */

#define ENC_OP_TIMING  9  /* (1 or 0): zero the two counters below and count, or stop -> 0 */

#define ENC_EXITED 3      /* RUN/RESUME: the program called exit; a[0] of page 0 is its status */

/* struct enc_req, extended: the first fields are enclave_abi.h's, so offsets are unchanged. */
struct enc_nreq {
	unsigned long seq;
	long          nr;
	long          a[6];
	unsigned long ptrs; /* bit i: a[i] is an offset into the shared buffer */
};

/* The data area for one call's buffers. One call is outstanding at a time, so every call reuses it. */
#define ENC_NDATA_OFF ENC_DATA_OFF
#define ENC_NDATA_LEN (0x100000 - ENC_DATA_OFF) /* the rest of the first MiB */

#define ENC_NR_MAX 512
struct enc_stats {
	unsigned long nbounces;            /* calls performed by the guest */
	unsigned long nlocal;              /* calls answered inside */
	unsigned long nrefused;            /* calls answered -ENOSYS */
	unsigned long nreject;             /* guest answers the checks refused (Iago) */
	unsigned long last_reject_nr;
	unsigned long last_refused_nr;
	unsigned long heap_brk, heap_map_pages, heap_map_peak;
	unsigned int  by_nr[ENC_NR_MAX];   /* bounces per system-call number */
	unsigned long t_n, t_cycles;       /* while timing: RESUMEs, and the cycles spent inside them */
};

/* The guest's half of the same measurement, in the shared buffer's second MiB (encnginx time). */
#define ENC_GTIME_OFF 0x140000
struct enc_gtime {
	unsigned long on, n, in_errand, outside; /* RESUMEs; cycles from call to return; cycles between them */
	unsigned long last;
};

#endif /* ENCLAVE_NGINX_ABI_H */
