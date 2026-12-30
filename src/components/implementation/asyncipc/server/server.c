/*
 * The server side of the asynchronous-IPC prototype (w14): one thread per mode, each
 * waiting on its own receive endpoint. See asyncipc.h.
 */
#include <cos_component.h>
#include <cos_kernel_api.h>
#include <llprint.h>
#include <ps.h>
#include <sched.h>
#include <capmgr.h>
#include <memmgr.h>
#include <asyncipc.h>

struct server {
	int                 mode;
	struct cos_aep_info aep;
	asndcap_t           reply; /* AIPC_PAIR: the client's endpoint */
};

static struct server    servers[AIPC_NRINGS];
static struct aipc_shm *shm;

/* Answer everything in the ring; returns how many. */
static inline int
ring_serve(struct aipc_ring *r)
{
	unsigned long tail;
	int           n = 0;

	/* a wake-up is a hint: the ring says whether there is work */
	for (tail = r->tail; tail != r->head; tail++, n++) {
		volatile word_t *slot = &r->slot[tail % AIPC_SLOTS];

		*slot = aipc_work(*slot);
	}
	if (unlikely(r->stamp)) r->t_out = ps_tsc();
	if (likely(n)) r->tail = tail;

	return n;
}

static void
server_loop(void *d)
{
	struct server    *s = d;
	struct aipc_ring *r = &shm->ring[s->mode];

	while (1) {
		int rcvd, n;

		cos_rcv(s->aep.rcv, RCV_ALL_PENDING, &rcvd);
		if (unlikely(r->stamp)) r->t_in = ps_tsc();

		n = ring_serve(r);
		r->wakeups++;
		if (unlikely(n == 0)) r->empty++;

		if ((s->mode == AIPC_PAIR || r->reply) && n) cos_asnd(s->reply, 0);
	}
}

int
asyncipc_setup(cbuf_t id, compid_t client, thdid_t client_tid)
{
	vaddr_t mem = 0;
	int     i;

	assert(sizeof(struct aipc_shm) <= AIPC_SHM_PAGES * PAGE_SIZE);
	if (memmgr_shared_page_map(id, &mem) != AIPC_SHM_PAGES || !mem) return -1;
	shm = (struct aipc_shm *)mem;

	for (i = 0; i < AIPC_NMODES; i++) {
		struct server *s      = &servers[i];
		int            owntc  = i == AIPC_POST;

		if (i == AIPC_PARENT) continue; /* see asyncipc_setup_core */
		s->mode = i;
		if (i == AIPC_PAIR) {
			s->reply = capmgr_asnd_create(client, client_tid);
			if (!s->reply) return -2;
		}
		/* sched_aep_create calls the function with the data only, not (rcv, data) */
		if (!sched_aep_create(&s->aep, (cos_aepthd_fn_t)server_loop, s, owntc, 0, 0, 0)) return -3;
		if (sched_thd_param_set(s->aep.tid, sched_param_pack(SCHEDP_PRIO, 10))) return -4;
	}

	return 0;
}

int
asyncipc_setup_core(compid_t client, thdid_t client_tid)
{
	int            core = cos_cpuid();
	int            mode = core ? AIPC_XCORE + core - 1 : AIPC_PARENT;
	struct server *s    = &servers[mode];

	if (!shm) return -1;
	s->mode  = mode;
	s->reply = capmgr_asnd_create(client, client_tid);
	if (!s->reply) return -2;
	if (!sched_aep_create(&s->aep, (cos_aepthd_fn_t)server_loop, s, 0, core ? 0 : client_tid, 0, 0)) return -3;
	if (sched_thd_param_set(s->aep.tid, sched_param_pack(SCHEDP_PRIO, 10))) return -4;

	return 0;
}

int
asyncipc_poll(void)
{
	struct aipc_ring *r = &shm->ring[AIPC_XCORE + cos_cpuid() - 1];

	while (!r->stop) {
		if (r->tail == r->head) continue;
		if (unlikely(r->stamp)) r->t_in = ps_tsc();
		ring_serve(r);
	}

	return 0;
}

thdid_t
asyncipc_server(int mode)
{
	return mode >= 0 && mode < AIPC_NRINGS ? servers[mode].aep.tid : 0;
}

word_t
asyncipc_sinv(word_t v)
{
	return aipc_work(v);
}

compid_t
asyncipc_compid(void)
{
	return cos_compid();
}

int
main(void)
{
	/* the threads made in asyncipc_setup do the work */
	sched_thd_block(0);

	return 0;
}
