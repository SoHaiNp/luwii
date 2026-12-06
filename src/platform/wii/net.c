/* newlib: usleep, and SOCK_NONBLOCK in libogc's sys/socket.h. */
#define _DEFAULT_SOURCE
#include "platform/wii/net.h"

#include <errno.h>
#include <poll.h>
#include <string.h>
#include <unistd.h>

#include <network.h>
#include <ogc/lwp_watchdog.h>

#include "core/http_client.h"
#include "core/log.h"
#include "core/net_resolve.h"

#define MOD "net"
/* How long send and recv wait for the socket before "try again". */
#define WAIT_MS 50
/* How often a connection attempt checks its timeout and the stop. */
#define CONNECT_SLICE_MS 100
/* Bringing the network up: net_init (libogc) waits up to ~3 s for the
 * link and ~10 s for an address. libogc's if_config would retry a timeout
 * up to 32 times (minutes, with Wi-Fi set up but out of reach) and cannot
 * be interrupted; this does its own tries: "not yet" (EAGAIN) up to
 * NET_UP_TRIES times, 50 ms apart, a timeout at most NET_UP_TIMEOUTS times,
 * and watches the queue's stop every UP_SLICE_MS, aborting net_init then. */
#define NET_UP_TRIES 32
#define NET_UP_TIMEOUTS 2
#define UP_SLICE_MS 50
/* After a failed bring-up (#92), the next one comes with the first request
 * at least this long after it, the pause doubling up to UP_RETRY_MAX_MS:
 * one bad moment at the start (a real Wii once got -24 from IOS after
 * ~30 s, and was up in 3 s minutes later) no longer costs the session, and
 * a Wii with no network is not kept busy bringing it up. */
#define UP_RETRY_MS 60000u
#define UP_RETRY_MAX_MS 300000u
/* --test-net-fail: the error a made-up failed bring-up returns (the one
 * IOS gave on the real Wii). */
#define TEST_FAIL_ERROR (-24)
/* Stopping while the bring-up is being aborted: libogc waits for the IOS
 * call in progress (link status, DHCP), which answers within seconds. */
#define ABORT_WAIT_MS 15000
/* At most one IOS call per recv and send: libogc splits larger ones into
 * 32 KB blocks (NET_HEAP_SIZE / 2 in network_wii.c), and when a later block
 * answers "try again" it returns that and drops the count of what earlier
 * blocks moved (data lost on recv, sent twice on send). */
#define IO_BLOCK (32u * 1024u)
/* Below the main thread (64 in LWP terms): the worker runs only while the
 * main thread waits. 0x80: do not turn on time slicing (libogc's
 * LWP_CreateThread would otherwise, for all threads). */
#define WORKER_PRIORITY 48
#define WORKER_NO_TIMESLICE 0x80
/* The HTTP client keeps its 48 KB buffer on the heap; the rest is small. */
#define WORKER_STACK (64 * 1024)

static volatile bool net_up;
/* The bring-ups after the first (#92): how many failed in a row, and when
 * the next may come (the worker's only). retry_asked is set by the main
 * thread (lw_http_wii_retry_now) and cleared by the worker when it brings
 * the network up: a bring-up failing meanwhile cannot lose it. */
static unsigned up_failures;
static uint32_t up_retry_at;
static volatile bool retry_asked;
static unsigned up_retry_ms = UP_RETRY_MS;
static unsigned test_fail_ups; /* --test-net-fail: bring-ups made to fail */
/* What the worker is doing, for the log when stopping it is slow: string
 * literals only, so the main thread can read the pointer at any moment. */
static const char *volatile doing = "not started";
static volatile uint32_t doing_since;
static unsigned test_stall_ms;

static uint32_t clock_ms(void)
{
	return (uint32_t)ticks_to_millisecs(gettime());
}

/* The time counts from when the label changed (a recv every 50 ms keeps
 * "receiving" and its start). */
static void set_doing(const char *what)
{
	if (doing == what)
		return;
	doing_since = clock_ms();
	doing = what;
}

static const char aborting_up[] = "aborting the network bring-up";

/* ---- log lock -------------------------------------------------------------- */

static mutex_t log_mutex;
static bool log_mutex_ready;

static void log_lock(void *user)
{
	(void)user;
	LWP_MutexLock(log_mutex);
}

static void log_unlock(void *user)
{
	(void)user;
	LWP_MutexUnlock(log_mutex);
}

bool lw_wii_log_lock_install(void)
{
	if (log_mutex_ready)
		return true;
	if (LWP_MutexInit(&log_mutex, false) < 0) {
		LW_LOGE(MOD, "could not create the log lock");
		return false;
	}
	log_mutex_ready = true;
	lw_log_set_lock(log_lock, log_unlock, NULL);
	return true;
}

/* ---- sockets --------------------------------------------------------------- */

static uint32_t net_clock_ms(void *user)
{
	(void)user;
	return clock_ms();
}

static void net_sleep_ms(void *user, unsigned ms)
{
	(void)user;
	usleep(ms * 1000u);
}

/* > 0 ready, 0 timed out, < 0 error. */
static s32 wait_socket(s32 s, u32 events, s32 timeout_ms)
{
	struct pollsd sd;

	sd.socket = s;
	sd.events = events;
	sd.revents = 0;
	return net_poll(&sd, 1, timeout_ms);
}

/* net_gethostbyname answers in a static buffer: only the worker calls it. */
static int lookup(void *user, const char *host, uint32_t *addrs, int max)
{
	struct hostent *he;
	uint32_t a;
	int n = 0;

	(void)user;
	set_doing("looking up a name (cannot be interrupted)");
	if (test_stall_ms) { /* tests: a lookup that does not come back */
		usleep(test_stall_ms * 1000u);
		test_stall_ms = 0;
	}
	he = net_gethostbyname(host);
	set_doing("connecting");
	if (!he || !he->h_addr_list || he->h_length != 4)
		return errno < 0 ? errno : errno > 0 ? -errno : -1;
	for (; n < max && he->h_addr_list[n]; n++) {
		memcpy(&a, he->h_addr_list[n], 4);
		addrs[n] = ntohl(a);
	}
	return n;
}

/* One address: 0 and *s, or a negative error code. calls counts the
 * net_connect calls (more than one: the non-blocking path was taken). */
static s32 connect_one(uint32_t addr, unsigned port, uint32_t start, unsigned timeout_ms,
                       bool (*stop)(void *stop_user), void *stop_user, s32 *s_out, int *calls)
{
	struct sockaddr_in sa;
	uint32_t spent;
	s32 s, ret;

	s = net_socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, IPPROTO_IP);
	if (s < 0)
		return s;
	memset(&sa, 0, sizeof sa);
	sa.sin_len = sizeof sa;
	sa.sin_family = AF_INET;
	sa.sin_port = htons((u16)port);
	sa.sin_addr.s_addr = htonl(addr);
	/* Non-blocking: connect answers "in progress"; wait until the socket
	 * is writable, then connect again, which says "already connected" or
	 * gives the real error (no SO_ERROR on the Wii). */
	for (*calls = 1;; ++*calls) {
		ret = net_connect(s, (struct sockaddr *)&sa, sizeof sa);
		if (ret == 0 || ret == -EISCONN) {
			*s_out = s;
			return 0;
		}
		if (ret != -EINPROGRESS && ret != -EALREADY && ret != -EAGAIN)
			break;
		spent = clock_ms() - start;
		if (spent >= timeout_ms) {
			ret = -ETIMEDOUT;
			break;
		}
		if (stop && stop(stop_user)) {
			ret = -ECANCELED;
			break;
		}
		ret = wait_socket(s, POLLOUT,
		                  (s32)(timeout_ms - spent < CONNECT_SLICE_MS ? timeout_ms - spent
		                                                              : CONNECT_SLICE_MS));
		if (ret < 0)
			break; /* poll itself failed: no busy loop */
	}
	net_close(s);
	return ret;
}

static bool network_up(struct lw_http_wii *h);

/* Before each request, ahead of its timeouts (lw_net_ops.prepare): the
 * network, if down, brought up again here on the worker, once the pause
 * is over or a retry was asked for (one bring-up at a time: there is one
 * worker; never on the game's thread); otherwise the request fails at
 * once, as before #92. */
static bool wii_prepare(void *user)
{
	int32_t left;

	if (net_up)
		return true;
	left = (int32_t)(up_retry_at - clock_ms());
	if (left > 0 && !retry_asked) {
		LW_LOGD(MOD, "the network is down: next bring-up in %ld ms", (long)left);
		return false;
	}
	return network_up(user);
}

static long wii_connect(void *user, const char *host, unsigned port, unsigned timeout_ms,
                        bool (*stop)(void *stop_user), void *stop_user)
{
	const struct lw_resolver resolver = { NULL, lookup, net_sleep_ms, net_clock_ms };
	uint32_t addrs[LW_RESOLVE_MAX_ADDRS], addr, start = clock_ms();
	s32 s = -1, ret = -1;
	int n, i, calls;

	(void)user;
	if (!net_up)
		return LW_NET_ERROR;
	set_doing("connecting");
	/* timeout_ms covers the lookup and the connection, as on Linux. */
	n = lw_resolve(&resolver, host, addrs, LW_RESOLVE_MAX_ADDRS, timeout_ms, stop, stop_user);
	if (n < 1) {
		LW_LOGD(MOD, "%s: no address (%d)", host, n);
		return LW_NET_ERROR;
	}
	for (i = 0; i < n; i++) {
		addr = addrs[i];
		calls = 0;
		ret = connect_one(addr, port, start, timeout_ms, stop, stop_user, &s, &calls);
		LW_LOGD(MOD, "connect %s (%u.%u.%u.%u:%u): %s (%d) after %lu ms, %d call%s", host,
		        (unsigned)(addr >> 24), (unsigned)(addr >> 16 & 255), (unsigned)(addr >> 8 & 255),
		        (unsigned)(addr & 255), port, ret == 0 ? "connected" : "failed", (int)ret,
		        (unsigned long)(clock_ms() - start), calls, calls == 1 ? "" : "s");
		if (ret == 0)
			return s;
		if (ret == -ETIMEDOUT || ret == -ECANCELED)
			break;
	}
	return LW_NET_ERROR;
}

static long wii_send(void *user, long handle, const void *data, size_t len)
{
	s32 n;

	(void)user;
	set_doing("sending");
	if (len > IO_BLOCK)
		len = IO_BLOCK;
	n = net_send((s32)handle, data, (s32)len, 0);
	if (n > 0)
		return (long)n;
	if (n == 0 || n == -EAGAIN) {
		wait_socket((s32)handle, POLLOUT, WAIT_MS);
		return LW_NET_AGAIN;
	}
	/* IOS's own code (#92): "send failed" alone does not say why. */
	LW_LOGD(MOD, "send failed: %d", (int)n);
	return LW_NET_ERROR;
}

static long wii_recv(void *user, long handle, void *buf, size_t len)
{
	s32 n;

	(void)user;
	set_doing("receiving");
	n = wait_socket((s32)handle, POLLIN, WAIT_MS);
	if (n == 0)
		return LW_NET_AGAIN;
	if (n < 0) { /* poll itself failed */
		LW_LOGD(MOD, "waiting to receive failed: %d", (int)n);
		return LW_NET_ERROR;
	}
	if (len > IO_BLOCK)
		len = IO_BLOCK;
	n = net_recv((s32)handle, buf, (s32)len, 0);
	if (n >= 0)
		return (long)n;
	if (n == -EAGAIN)
		return LW_NET_AGAIN;
	/* IOS's own code (#92): "receive failed" alone does not say whether
	 * the connection was reset, timed out or something else. */
	LW_LOGD(MOD, "recv failed: %d", (int)n);
	return LW_NET_ERROR;
}

static void wii_close(void *user, long handle)
{
	(void)user;
	net_close((s32)handle);
}

/* user: the struct lw_http_wii (set by the worker: wii_prepare may bring
 * the network up). */
static const struct lw_net_ops net_wii = {
	NULL, wii_connect, wii_send, wii_recv, wii_close, net_clock_ms, net_sleep_ms, wii_prepare
};

/* ---- worker thread --------------------------------------------------------- */

static void sync_lock(void *user)
{
	LWP_MutexLock(((struct lw_http_wii *)user)->mutex);
}

static void sync_unlock(void *user)
{
	LWP_MutexUnlock(((struct lw_http_wii *)user)->mutex);
}

static void sync_wait(void *user)
{
	struct lw_http_wii *h = user;

	set_doing("waiting for a request");
	LWP_CondWait(h->cond, h->mutex);
	set_doing("starting a request");
}

static void sync_wake(void *user)
{
	LWP_CondSignal(((struct lw_http_wii *)user)->cond);
}

struct up_wait {
	volatile bool done;
	volatile s32 result;
};

/* Runs from libogc's IOS callbacks and alarms: only sets the flags. */
static s32 up_done(s32 result, void *usrdata)
{
	struct up_wait *w = usrdata;

	w->result = result;
	w->done = true;
	return 0;
}

/* One net_init, watching the stop. 0, a negative error, or -ECANCELED
 * (aborted: net_deinit makes libogc end its chain and call back). */
static s32 net_init_once(struct lw_http_wii *h)
{
	struct up_wait w = { false, 0 };
	s32 ret = net_init_async(up_done, &w);

	if (ret < 0)
		return ret;
	if (ret == 0 && !w.done && net_get_status() == 0)
		return 0; /* already up: no callback comes */
	while (!w.done) {
		if (lw_http_queue_is_closed(&h->queue)) {
			set_doing(aborting_up);
			net_deinit(); /* aborts, and waits until libogc's chain ends */
			return -ECANCELED;
		}
		usleep(UP_SLICE_MS * 1000u);
	}
	return w.result;
}

/* The network up, with its address in ip: 0, or a negative error. */
static s32 bring_up(struct lw_http_wii *h, char *ip)
{
	int tries, timeouts = 0;
	s32 ret = -1;
	uint32_t start = clock_ms(), t;

	if (test_fail_ups) { /* tests: as the real Wii's failure, at once */
		test_fail_ups--;
		LW_LOGD(MOD, "--test-net-fail: this bring-up fails (%d)", TEST_FAIL_ERROR);
		return TEST_FAIL_ERROR;
	}
	for (tries = 0; tries < NET_UP_TRIES; tries++) {
		if (lw_http_queue_is_closed(&h->queue))
			return -ECANCELED;
		set_doing("bringing the network up");
		t = clock_ms();
		ret = net_init_once(h);
		LW_LOGD(MOD, "net_init try %d: %d after %lu ms (%lu ms in all)", tries + 1, (int)ret,
		        (unsigned long)(clock_ms() - t), (unsigned long)(clock_ms() - start));
		if (ret == -ETIMEDOUT && ++timeouts < NET_UP_TIMEOUTS) {
			LW_LOGD(MOD, "no address yet, trying again");
			continue;
		}
		if (ret != -EAGAIN)
			break;
		usleep(50 * 1000);
	}
	if (ret < 0)
		return ret;
	/* Up: if_config only reads the address now (its net_init returns at
	 * once). */
	set_doing("reading the network address");
	return if_config(ip, NULL, NULL, true, 1);
}

/* On the worker: one bring-up, logged once at info with its outcome. After
 * a failure, the next comes with the first request after a pause (60 s,
 * doubling up to 5 min), never on its own: a Wii nobody asks anything of
 * is left alone. true if the network is up. */
static bool network_up(struct lw_http_wii *h)
{
	char ip[16] = "";
	uint32_t start = clock_ms(), pause;
	s32 ret;

	retry_asked = false; /* any bring-up answers the ask */
	if (up_failures)
		LW_LOGI(MOD, "bringing the network up again (retry %u)", up_failures);
	else
		LW_LOGI(MOD, "bringing the network up");
	ret = bring_up(h, ip);
	net_up = ret >= 0;
	if (net_up) {
		LW_LOGI(MOD, "network up: %s, after %lu ms", ip, (unsigned long)(clock_ms() - start));
		up_failures = 0;
		return true;
	}
	if (ret == -ECANCELED)
		return false; /* closing: no retry */
	pause = up_retry_ms;
	for (unsigned i = 0; i < up_failures && pause < UP_RETRY_MAX_MS; i++)
		pause *= 2;
	if (pause > UP_RETRY_MAX_MS)
		pause = UP_RETRY_MAX_MS;
	up_failures++;
	up_retry_at = clock_ms() + pause;
	/* The time it took is logged for the real Wii's rounds: a bring-up
	 * runs on the worker, below the game, but IOS works meanwhile. */
	LW_LOGW(MOD, "network unavailable (%d) after %lu ms: trying again with the next request "
	             "after %lu %s", (int)ret, (unsigned long)(clock_ms() - start),
	        (unsigned long)(pause < 1000 ? pause : pause / 1000), pause < 1000 ? "ms" : "s");
	return false;
}

static void *worker(void *arg)
{
	struct lw_http_wii *h = arg;
	struct lw_net_ops ops = net_wii;

	ops.user = h;
	up_failures = 0;
	(void)network_up(h);
	lw_http_queue_run(&h->queue, &ops);
	set_doing("done");
	h->finished = true;
	return NULL;
}

bool lw_http_wii_start(struct lw_http_wii *h, const struct lw_http_config *config)
{
	struct lw_http_sync sync;

	h->running = false;
	h->finished = false;
	sync.user = h;
	sync.lock = sync_lock;
	sync.unlock = sync_unlock;
	sync.wait = sync_wait;
	sync.wake = sync_wake;
	if (!lw_http_queue_init(&h->queue, &sync, config)) {
		LW_LOGE(MOD, "invalid HTTP settings (the user agent is missing, too long or not printable)");
		return false;
	}
	if (LWP_MutexInit(&h->mutex, false) < 0) {
		LW_LOGE(MOD, "could not create the HTTP lock");
		return false;
	}
	if (LWP_CondInit(&h->cond) < 0) {
		LWP_MutexDestroy(h->mutex);
		LW_LOGE(MOD, "could not create the HTTP lock");
		return false;
	}
	if (!lw_wii_log_lock_install()) {
		LWP_CondDestroy(h->cond);
		LWP_MutexDestroy(h->mutex);
		return false;
	}
	if (LWP_CreateThread(&h->thread, worker, h, NULL, WORKER_STACK,
	                     WORKER_PRIORITY | WORKER_NO_TIMESLICE) < 0) {
		LWP_CondDestroy(h->cond);
		LWP_MutexDestroy(h->mutex);
		LW_LOGE(MOD, "could not start the HTTP thread");
		return false;
	}
	h->running = true;
	return true;
}

bool lw_http_wii_stop(struct lw_http_wii *h, unsigned wait_ms)
{
	uint32_t start = clock_ms();

	if (!h->running)
		return true;
	lw_http_queue_close(&h->queue);
	/* The main thread sleeping lets the (lower) worker run and end. */
	while (!h->finished && clock_ms() - start < wait_ms)
		usleep(10 * 1000);
	/* Aborting the bring-up waits for the IOS call in progress to answer;
	 * leaving then would let libogc's callback run (and free memory) in
	 * the middle of the exit. It does answer: wait for it, longer. */
	if (!h->finished && doing == aborting_up) {
		LW_LOGW(MOD, "the network bring-up is still being aborted after %u ms: waiting up to "
		             "%u ms more", wait_ms, ABORT_WAIT_MS);
		while (!h->finished && doing == aborting_up && clock_ms() - start < wait_ms + ABORT_WAIT_MS)
			usleep(10 * 1000);
		/* Aborted: a moment for the worker to return. */
		for (uint32_t t = clock_ms(); !h->finished && clock_ms() - t < 500;)
			usleep(10 * 1000);
	}
	h->running = false;
	if (!h->finished) {
		/* Left as it is: its lock, the queue and the network stay, since
		 * it may still use them; nothing of it is touched again. */
		const char *what = doing;

		LW_LOGW(MOD, "the network worker is still %s (for %lu ms) after %u ms: leaving without it",
		        what, (unsigned long)(clock_ms() - doing_since), wait_ms);
		return false;
	}
	LWP_JoinThread(h->thread, NULL);
	lw_http_queue_poll(&h->queue);
	LWP_CondDestroy(h->cond);
	LWP_MutexDestroy(h->mutex);
	if (net_up) {
		net_deinit();
		net_up = false;
	}
	LW_LOGI(MOD, "network stopped in %lu ms", (unsigned long)(clock_ms() - start));
	return true;
}

bool lw_http_wii_online(void)
{
	return net_up;
}

void lw_http_wii_retry_now(void)
{
	retry_asked = true;
}

void lw_http_wii_test_stall(unsigned ms)
{
	test_stall_ms = ms;
}

void lw_http_wii_test_fail(unsigned count, unsigned pause_ms)
{
	test_fail_ups = count;
	if (pause_ms)
		up_retry_ms = pause_ms;
}
