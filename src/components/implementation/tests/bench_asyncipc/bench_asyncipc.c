/*
 * Asynchronous IPC between two components, measured beside a synchronous invocation of the
 * same component in the same boot (w14). One client thread, bound to a receive endpoint of
 * its own; the server's threads have a lower scheduler priority and run only when sent to.
 *
 * Every request is checked: the reply must be the request plus one.
 */
#include <cos_component.h>
#include <cos_kernel_api.h>
#include <llprint.h>
#include <ps.h>
#include <sched.h>
#include <capmgr.h>
#include <memmgr.h>
#include <cos_time.h>
#include <asyncipc.h>

#define N 10000

static struct cos_aep_info client_aep;
static volatile int        ready;
static struct aipc_shm    *shm;
static asndcap_t           snd[AIPC_NMODES];
static cycles_t            v[N], v2[N];
static unsigned long       errors, resends;
static word_t              seq;

static const char *names[AIPC_NMODES] = { "sched", "pair", "parent", "post" };

static inline cycles_t
now(void)
{
	asm volatile("lfence" ::: "memory");
	return ps_tsc();
}

static void
sort(cycles_t *a, int n)
{
	int gap, i, j;

	for (gap = n / 2; gap > 0; gap /= 2) {
		for (i = gap; i < n; i++) {
			cycles_t t = a[i];

			for (j = i; j >= gap && a[j - gap] > t; j -= gap) a[j] = a[j - gap];
			a[j] = t;
		}
	}
}

static void
report(const char *arm, const char *what, int batch, cycles_t *a)
{
	cycles_t tot = 0;
	int      i;

	for (i = 0; i < N; i++) tot += a[i];
	sort(a, N);
	printc("AIPC %s %s batch %d n %d min %llu p50 %llu p90 %llu p99 %llu max %llu avg %llu\n", arm, what, batch, N,
	       a[0], a[N / 2], a[N * 9 / 10], a[N * 99 / 100], a[N - 1], tot / N);
}

/* Post @batch requests, wake the server once, and return when all are answered. */
static inline void
call(int mode, int batch)
{
	struct aipc_ring *r    = &shm->ring[mode];
	unsigned long     head = r->head;
	int               i, first = 1;

	for (i = 0; i < batch; i++) r->slot[(head + i) % AIPC_SLOTS] = seq + i;
	r->head = head + batch;

	/*
	 * Normally one pass. If the server was preempted half-way the send returns with the
	 * work unfinished, and we send again (which only resumes it).
	 */
	do {
		if (unlikely(!first)) resends++;
		first = 0;
		cos_asnd(snd[mode], 0);
		if (mode == AIPC_PAIR) {
			int         rcvd, blocked;
			thdid_t     tid;
			cycles_t    cyc;
			tcap_time_t to;

			cos_sched_rcv(client_aep.rcv, RCV_ALL_PENDING, 0, &rcvd, &tid, &blocked, &cyc, &to);
		}
	} while (unlikely(r->tail != r->head));
}

static inline void
check(int mode, int batch)
{
	struct aipc_ring *r = &shm->ring[mode];
	int               i;

	for (i = 0; i < batch; i++) {
		if (r->slot[(r->head - batch + i) % AIPC_SLOTS] != seq + i + 1) errors++;
	}
	seq += batch;
}

static void
bench_mode(int mode)
{
	struct aipc_ring *r = &shm->ring[mode];
	unsigned long     w0, e0, rs0 = resends, er0 = errors;
	int               i, batch;

	for (i = 0; i < 100; i++) {
		call(mode, 1);
		check(mode, 1);
	}
	w0 = r->wakeups;
	e0 = r->empty;
	for (batch = 1; batch <= AIPC_SLOTS; batch *= 2) {
		for (i = 0; i < N; i++) {
			cycles_t s = now();

			call(mode, batch);
			v[i] = now() - s;
			check(mode, batch);
		}
		if (batch == 1) printc("AIPC %s wakeups %lu empty %lu resends %lu for %d calls\n", names[mode], r->wakeups - w0, r->empty - e0, resends - rs0, N);
		report(names[mode], "roundtrip", batch, v);
	}

	/* a second pass with time stamps in the server, so that they do not disturb the first */
	r->stamp = 1;
	for (i = 0; i < N; i++) {
		cycles_t s = now(), e;

		call(mode, 1);
		e     = now();
		v[i]  = r->t_in - s;
		v2[i] = e - r->t_out;
		check(mode, 1);
	}
	r->stamp = 0;
	report(names[mode], "there", 1, v);
	report(names[mode], "back", 1, v2);
	printc("AIPC %s errors %lu resends %lu\n", names[mode], errors - er0, resends - rs0);
}

static void
client(void *d)
{
	cbuf_t  id;
	vaddr_t mem = 0;
	int     i, j, ret, batch;

	while (!ready) sched_thd_block_timeout(0, time_now() + (1 << 15));

	id = memmgr_shared_page_allocn(AIPC_SHM_PAGES, &mem);
	assert(id && mem);
	shm = (struct aipc_shm *)mem;
	memset(shm, 0, AIPC_SHM_PAGES * PAGE_SIZE);

	ret = asyncipc_setup(id, cos_compid(), client_aep.tid);
	printc("AIPC setup %d, client component %ld thread %ld\n", ret, cos_compid(), (long)cos_thdid());
	assert(ret == 0);
	for (i = 0; i < AIPC_NMODES; i++) {
		thdid_t t = asyncipc_server(i);

		snd[i] = capmgr_asnd_create(asyncipc_compid(), t);
		printc("AIPC %s server thread %ld, send endpoint %ld\n", names[i], (long)t, (long)snd[i]);
		assert(t && snd[i]);
	}

	/* an empty window, and the floor of any call into the kernel */
	for (i = 0; i < N; i++) {
		cycles_t s = now();

		v[i] = now() - s;
	}
	report("window", "empty", 0, v);
	for (i = 0; i < N; i++) {
		int      rcvd;
		cycles_t s = now();

		ret  = cos_rcv(client_aep.rcv, RCV_NON_BLOCKING | RCV_ALL_PENDING, &rcvd);
		v[i] = now() - s;
	}
	report("poll", "rcv-nonblocking", 0, v);

	/* thread migration */
	for (batch = 1; batch <= AIPC_SLOTS; batch *= 2) {
		for (i = 0; i < N; i++) {
			cycles_t s = now();

			for (j = 0; j < batch; j++) {
				if (unlikely(asyncipc_sinv(seq) != seq + 1)) errors++;
				seq++;
			}
			v[i] = now() - s;
		}
		report("sinv", "roundtrip", batch, v);
	}
	printc("AIPC sinv errors %lu\n", errors);

	/*
	 * A send to a receiver of lower priority: counted and queued, no switch. The server must
	 * not have run.
	 */
	for (i = 0; i < N; i++) {
		cycles_t s = now();

		cos_asnd(snd[AIPC_POST], 0);
		v[i] = now() - s;
	}
	report("post", "send", 0, v);
	printc("AIPC post server ran %lu times (0 expected)\n", shm->ring[AIPC_POST].wakeups);

	bench_mode(AIPC_SCHED);
	bench_mode(AIPC_PAIR);
	/* Last: from here on the kernel delivers this server's events to us, not to the scheduler. */
	bench_mode(AIPC_PARENT);

	printc("AIPC DONE errors %lu\n", errors);
	/* Never block: the scheduler does not know that AIPC_PARENT's server blocked. */
	while (1) ;
}

int
main(void)
{
	thdid_t tid;

	tid = sched_aep_create(&client_aep, (cos_aepthd_fn_t)client, NULL, 0, 0, 0, 0);
	assert(tid);
	ready = 1;
	sched_thd_param_set(tid, sched_param_pack(SCHEDP_PRIO, 4));
	sched_thd_block(0);

	return 0;
}
