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
/* if_config's max_retries: libogc 3.2.1 ignores it (it always tries
 * net_init up to 32 times, 50 ms apart, while the console says "not yet"). */
#define NET_UP_TRIES 32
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

static bool net_up;

static uint32_t clock_ms(void)
{
	return (uint32_t)ticks_to_millisecs(gettime());
}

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
	he = net_gethostbyname(host);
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
	if (len > IO_BLOCK)
		len = IO_BLOCK;
	n = net_send((s32)handle, data, (s32)len, 0);
	if (n > 0)
		return (long)n;
	if (n == 0 || n == -EAGAIN) {
		wait_socket((s32)handle, POLLOUT, WAIT_MS);
		return LW_NET_AGAIN;
	}
	return LW_NET_ERROR;
}

static long wii_recv(void *user, long handle, void *buf, size_t len)
{
	s32 n;

	(void)user;
	n = wait_socket((s32)handle, POLLIN, WAIT_MS);
	if (n == 0)
		return LW_NET_AGAIN;
	if (n < 0)
		return LW_NET_ERROR; /* poll itself failed */
	if (len > IO_BLOCK)
		len = IO_BLOCK;
	n = net_recv((s32)handle, buf, (s32)len, 0);
	if (n >= 0)
		return (long)n;
	return n == -EAGAIN ? LW_NET_AGAIN : LW_NET_ERROR;
}

static void wii_close(void *user, long handle)
{
	(void)user;
	net_close((s32)handle);
}

static const struct lw_net_ops net_wii = {
	NULL, wii_connect, wii_send, wii_recv, wii_close, net_clock_ms, net_sleep_ms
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

	LWP_CondWait(h->cond, h->mutex);
}

static void sync_wake(void *user)
{
	LWP_CondSignal(((struct lw_http_wii *)user)->cond);
}

static void *worker(void *arg)
{
	struct lw_http_wii *h = arg;
	char ip[16] = "";
	uint32_t start = clock_ms();
	s32 ret;

	ret = if_config(ip, NULL, NULL, true, NET_UP_TRIES);
	net_up = ret >= 0;
	if (net_up)
		LW_LOGI(MOD, "network up: %s, after %lu ms", ip, (unsigned long)(clock_ms() - start));
	else
		LW_LOGW(MOD, "network unavailable (%d) after %lu ms: requests will fail", (int)ret,
		        (unsigned long)(clock_ms() - start));
	lw_http_queue_run(&h->queue, &net_wii);
	return NULL;
}

bool lw_http_wii_start(struct lw_http_wii *h, const struct lw_http_config *config)
{
	struct lw_http_sync sync;

	h->running = false;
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

void lw_http_wii_stop(struct lw_http_wii *h)
{
	if (!h->running)
		return;
	lw_http_queue_close(&h->queue);
	LWP_JoinThread(h->thread, NULL);
	h->running = false;
	lw_http_queue_poll(&h->queue);
	LWP_CondDestroy(h->cond);
	LWP_MutexDestroy(h->mutex);
	if (net_up) {
		net_deinit();
		net_up = false;
	}
}
