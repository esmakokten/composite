#ifndef ASYNCIPC_H
#define ASYNCIPC_H

#include <cos_component.h>
#include <cos_types.h>

/***
 * Asynchronous IPC between two components, prototype (w14).
 *
 * A request is a word in a ring in shared memory; the send endpoint carries no
 * data, only "there is work". The server is a thread of its own that waits on a
 * receive endpoint, so (unlike a synchronous invocation) client and server are
 * two threads and each crossing is a thread switch.
 *
 * One server thread per mode; the modes differ in who runs when the server is
 * done:
 */
enum aipc_mode {
	AIPC_SCHED = 0, /* the server blocks in rcv, the scheduler dispatches the client */
	AIPC_PAIR,      /* the server sends to the client's own endpoint */
	AIPC_PARENT,    /* the server's endpoint is a child of the client's: blocking returns to it */
	AIPC_POST,      /* a lowest-priority server: the send does not switch */
	AIPC_NMODES,
	/* the server is on another core: the ring of core c (1..) is AIPC_XCORE + c - 1 */
	AIPC_XCORE = AIPC_NMODES,
	AIPC_NRINGS = AIPC_XCORE + NUM_CPU - 1
};

#define AIPC_SLOTS 64 /* power of two */

struct aipc_ring {
	/* written by the client */
	volatile unsigned long head __attribute__((aligned(64)));
	volatile int           stamp; /* should the server take time stamps? */
	volatile int           reply; /* cross-core: send to the client's endpoint when done? */
	volatile int           stop;  /* cross-core: leave asyncipc_poll */
	/* written by the server */
	volatile unsigned long tail __attribute__((aligned(64)));
	/* apart from the tail, which a client on another core may be spinning on */
	volatile unsigned long wakeups __attribute__((aligned(64))), empty; /* receives that returned; those that found no work */
	volatile cycles_t      t_in, t_out;
	/* request in, reply out */
	volatile word_t        slot[AIPC_SLOTS] __attribute__((aligned(64)));
};

struct aipc_shm {
	struct aipc_ring ring[AIPC_NRINGS];
};
#define AIPC_SHM_PAGES 2

/* Both transports apply this to each request. */
static inline word_t aipc_work(word_t v) { return v + 1; }

/* Map the rings and create the server threads. @client_tid must be bound to a receive endpoint. */
int     asyncipc_setup(cbuf_t shm, compid_t client, thdid_t client_tid);
/* The server thread of a mode, to ask the capability manager for a send endpoint to it. */
thdid_t asyncipc_server(int mode);
/*
 * Create the server thread of the calling core, after asyncipc_setup. On core 0 that is
 * AIPC_PARENT, and from then on the client must not sleep: the scheduler is not told that this
 * server blocked, so it dispatches it, and the server blocking again wakes its parent, the client.
 */
int     asyncipc_setup_core(compid_t client, thdid_t client_tid);
/* Serve this core's ring by spinning on it, on the caller's thread, until ring->stop. */
int     asyncipc_poll(void);
/* The server's component id. */
compid_t asyncipc_compid(void);
/* The baseline: the same work by synchronous invocation (thread migration). */
word_t  asyncipc_sinv(word_t v);

#endif /* ASYNCIPC_H */
