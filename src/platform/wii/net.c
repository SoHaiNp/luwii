/* newlib: usleep, and SOCK_NONBLOCK in libogc's sys/socket.h. */
#define _DEFAULT_SOURCE
#include "platform/wii/net.h"

#include <errno.h>
#include <poll.h>
#include <string.h>
#include <unistd.h>

#include <network.h>
#include <ogc/lwp_watchdog.h>

#include "core/http.h"
#include "core/http_client.h"
#include "core/log.h"
#include "core/net_resolve.h"

#define MOD "net"
/* How long send and recv wait for the socket before "try again". */
#define WAIT_MS 50
/* How often a connection attempt checks its timeout and the stop. */
#define CONNECT_SLICE_MS 100
/* if_config's tries of net_init while the console answers "not yet". */
#define NET_UP_TRIES 20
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

void lw_wii_log_lock_install(void)
{
	if (log_mutex_ready)
		return;
	if (LWP_MutexInit(&log_mutex, false) < 0) {
		LW_LOGE(MOD, "could not create the log lock");
		return;
	}
	log_mutex_ready = true;
	lw_log_set_lock(log_lock, log_unlock, NULL);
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

static int lookup(void *user, const char *host, uint32_t *addr)
{
	struct hostent *he;
	uint32_t a;

	(void)user;
	he = net_gethostbyname(host);
	if (!he || !he->h_addr_list || !he->h_addr_list[0] || he->h_length != 4)
		return errno < 0 ? errno : errno > 0 ? -errno : -1;
	memcpy(&a, he->h_addr_list[0], 4);
	*addr = ntohl(a);
	return 0;
}

static long wii_connect(void *user, const char *host, unsigned port, unsigned timeout_ms,
                        bool (*stop)(void *stop_user), void *stop_user)
{
	const struct lw_resolver resolver = { NULL, lookup, net_sleep_ms, net_clock_ms };
	struct sockaddr_in sa;
	uint32_t addr, start = clock_ms(), spent;
	s32 s, ret;
	int err;

	(void)user;
	if (!net_up)
		return LW_NET_ERROR;
	err = lw_resolve(&resolver, host, &addr, stop, stop_user);
	if (err != 0) {
		LW_LOGD(MOD, "%s: no address (%d)", host, err);
		return LW_NET_ERROR;
	}
	s = net_socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, IPPROTO_IP);
	if (s < 0) {
		LW_LOGD(MOD, "socket: %d", (int)s);
		return LW_NET_ERROR;
	}
	memset(&sa, 0, sizeof sa);
	sa.sin_len = sizeof sa;
	sa.sin_family = AF_INET;
	sa.sin_port = htons((u16)port);
	sa.sin_addr.s_addr = htonl(addr);
	/* Non-blocking: connect answers "in progress"; wait until the socket
	 * is writable, then connect again, which says "already connected" or
	 * gives the real error (no SO_ERROR on the Wii). */
	for (;;) {
		ret = net_connect(s, (struct sockaddr *)&sa, sizeof sa);
		if (ret == 0 || ret == -EISCONN) {
			ret = 0;
			break;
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
		wait_socket(s, POLLOUT,
		            (s32)(timeout_ms - spent < CONNECT_SLICE_MS ? timeout_ms - spent
		                                                        : CONNECT_SLICE_MS));
	}
	LW_LOGD(MOD, "connect %s (%u.%u.%u.%u:%u): %s (%d) after %lu ms", host, (unsigned)(addr >> 24),
	        (unsigned)(addr >> 16 & 255), (unsigned)(addr >> 8 & 255), (unsigned)(addr & 255),
	        port, ret == 0 ? "connected" : "failed", (int)ret,
	        (unsigned long)(clock_ms() - start));
	if (ret != 0) {
		net_close(s);
		return LW_NET_ERROR;
	}
	return s;
}

static long wii_send(void *user, long handle, const void *data, size_t len)
{
	s32 n;

	(void)user;
	if (len > LW_HTTP_RECV_CHUNK)
		len = LW_HTTP_RECV_CHUNK;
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
	if (wait_socket((s32)handle, POLLIN, WAIT_MS) == 0)
		return LW_NET_AGAIN;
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
	lw_wii_log_lock_install();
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
