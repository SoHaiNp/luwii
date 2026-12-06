/* getaddrinfo, poll, clock_gettime, nanosleep and pthreads are POSIX, not
 * C99; SOCK_CLOEXEC and SOCK_NONBLOCK need _DEFAULT_SOURCE on glibc. */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE

#include "platform/common/http_posix.h"

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "core/log.h"

#define MOD "http"
/* How long recv waits for data before answering "try again". */
#define RECV_WAIT_MS 50
/* How often a connection attempt checks whether to give up. */
#define CONNECT_SLICE_MS 100

/* Without it, writing to a connection the server closed kills the program
 * with SIGPIPE. Linux has MSG_NOSIGNAL; BSDs and macOS have SO_NOSIGPIPE. */
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#if !defined(SO_NOSIGPIPE)
#error "no way to keep send() from raising SIGPIPE on this system"
#endif
#endif

/* ---- sockets ------------------------------------------------------------- */

static uint32_t posix_clock_ms(void *user)
{
	struct timespec ts;

	(void)user;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint32_t)((uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u);
}

static void posix_sleep_ms(void *user, unsigned ms)
{
	struct timespec ts;

	(void)user;
	ts.tv_sec = (time_t)(ms / 1000);
	ts.tv_nsec = (long)(ms % 1000) * 1000000L;
	while (nanosleep(&ts, &ts) == -1 && errno == EINTR)
		;
}

/* poll on one descriptor: > 0 ready, 0 timed out, < 0 error. */
static int wait_fd(int fd, short events, int timeout_ms)
{
	struct pollfd pfd;
	int r;

	pfd.fd = fd;
	pfd.events = events;
	pfd.revents = 0;
	do
		r = poll(&pfd, 1, timeout_ms);
	while (r < 0 && errno == EINTR);
	return r;
}

static bool would_block(void)
{
	return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
}

/* A non-blocking TCP socket that does not leak into child processes. */
static int open_socket(const struct addrinfo *ai)
{
	int fd;
#if defined(SOCK_CLOEXEC) && defined(SOCK_NONBLOCK)
	fd = socket(ai->ai_family, ai->ai_socktype | SOCK_CLOEXEC | SOCK_NONBLOCK, ai->ai_protocol);
#else
	int flags;

	fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
	if (fd >= 0 && (fcntl(fd, F_SETFD, FD_CLOEXEC) < 0 || (flags = fcntl(fd, F_GETFL, 0)) < 0 ||
	                fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)) {
		close(fd);
		fd = -1;
	}
#endif
#ifdef SO_NOSIGPIPE
	if (fd >= 0) {
		int on = 1;

		setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
	}
#endif
	return fd;
}

/* Tries the addresses the name resolves to, in turn, all within one
 * timeout_ms, checking stop every CONNECT_SLICE_MS. IPv4 only, like the
 * Wii (the URL parser refuses IPv6 literals): a machine with broken IPv6
 * does not wait on addresses it cannot reach. */
static long posix_connect(void *user, const char *host, unsigned port, unsigned timeout_ms,
                          bool (*stop)(void *stop_user), void *stop_user)
{
	struct addrinfo hints, *list = NULL, *ai;
	char service[8];
	int fd = -1, so_error, r;
	socklen_t so_len;
	uint32_t start = posix_clock_ms(NULL), spent;
	bool connected = false;

	(void)user;
	memset(&hints, 0, sizeof hints);
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	snprintf(service, sizeof service, "%u", port);
	if (getaddrinfo(host, service, &hints, &list) != 0)
		return LW_NET_ERROR;

	for (ai = list; ai && !connected; ai = ai->ai_next) {
		fd = open_socket(ai);
		if (fd < 0)
			continue;
		if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) {
			connected = true;
			break;
		}
		if (errno == EINPROGRESS) {
			for (;;) {
				spent = posix_clock_ms(NULL) - start;
				if (spent >= timeout_ms || (stop && stop(stop_user)))
					break;
				r = wait_fd(fd, POLLOUT, (int)(timeout_ms - spent < CONNECT_SLICE_MS
				                                ? timeout_ms - spent : CONNECT_SLICE_MS));
				if (r < 0)
					break;
				if (r > 0) {
					so_error = 0;
					so_len = sizeof so_error;
					connected = getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_error, &so_len) == 0 &&
					            so_error == 0;
					break;
				}
			}
		}
		if (!connected) {
			close(fd);
			fd = -1;
		}
	}
	freeaddrinfo(list);
	return connected ? fd : LW_NET_ERROR;
}

static long posix_send(void *user, long handle, const void *data, size_t len)
{
	ssize_t n;

	(void)user;
	n = send((int)handle, data, len, MSG_NOSIGNAL);
	if (n > 0)
		return (long)n;
	if (n == 0 || would_block()) {
		wait_fd((int)handle, POLLOUT, RECV_WAIT_MS);
		return LW_NET_AGAIN;
	}
	/* The system's code, as the Wii logs IOS's (#92); this is the worker. */
	{
		int e = errno;

		if (lw_log_has_lock())
			LW_LOGD(MOD, "send failed: %d (%s)", -e, strerror(e));
	}
	return LW_NET_ERROR;
}

static long posix_recv(void *user, long handle, void *buf, size_t len)
{
	ssize_t n;

	(void)user;
	if (wait_fd((int)handle, POLLIN, RECV_WAIT_MS) == 0)
		return LW_NET_AGAIN;
	n = recv((int)handle, buf, len, 0);
	if (n >= 0)
		return (long)n;
	if (would_block())
		return LW_NET_AGAIN;
	/* The system's code, as the Wii logs IOS's (#92); this is the worker. */
	{
		int e = errno;

		if (lw_log_has_lock())
			LW_LOGD(MOD, "recv failed: %d (%s)", -e, strerror(e));
	}
	return LW_NET_ERROR;
}

static void posix_close(void *user, long handle)
{
	(void)user;
	close((int)handle);
}

static const struct lw_net_ops net_posix = {
	NULL, posix_connect, posix_send, posix_recv, posix_close, posix_clock_ms, posix_sleep_ms, NULL
};

const struct lw_net_ops *lw_net_posix(void)
{
	return &net_posix;
}

/* ---- worker thread ------------------------------------------------------- */

/* The worker logs at debug level, so the log needs a lock from the first
 * start on. Static: it outlives every start and stop. */
static pthread_mutex_t log_mutex = PTHREAD_MUTEX_INITIALIZER;

static void log_lock(void *user)
{
	(void)user;
	pthread_mutex_lock(&log_mutex);
}

static void log_unlock(void *user)
{
	(void)user;
	pthread_mutex_unlock(&log_mutex);
}

static void sync_lock(void *user)
{
	pthread_mutex_lock(&((struct lw_http_posix *)user)->mutex);
}

static void sync_unlock(void *user)
{
	pthread_mutex_unlock(&((struct lw_http_posix *)user)->mutex);
}

static void sync_wait(void *user)
{
	struct lw_http_posix *h = user;

	pthread_cond_wait(&h->cond, &h->mutex);
}

static void sync_wake(void *user)
{
	pthread_cond_signal(&((struct lw_http_posix *)user)->cond);
}

static void *worker(void *arg)
{
	struct lw_http_posix *h = arg;

	lw_http_queue_run(&h->queue, lw_net_posix());
	return NULL;
}

bool lw_http_posix_start(struct lw_http_posix *h, const struct lw_http_config *config)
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
	if (pthread_mutex_init(&h->mutex, NULL) != 0) {
		LW_LOGE(MOD, "could not create the HTTP lock");
		return false;
	}
	if (pthread_cond_init(&h->cond, NULL) != 0) {
		pthread_mutex_destroy(&h->mutex);
		LW_LOGE(MOD, "could not create the HTTP lock");
		return false;
	}
	lw_log_set_lock(log_lock, log_unlock, NULL);
	if (pthread_create(&h->thread, NULL, worker, h) != 0) {
		pthread_cond_destroy(&h->cond);
		pthread_mutex_destroy(&h->mutex);
		LW_LOGE(MOD, "could not start the HTTP thread");
		return false;
	}
	h->running = true;
	return true;
}

void lw_http_posix_stop(struct lw_http_posix *h)
{
	if (!h->running)
		return;
	lw_http_queue_close(&h->queue);
	pthread_join(h->thread, NULL);
	h->running = false;
	lw_http_queue_poll(&h->queue);
	pthread_cond_destroy(&h->cond);
	pthread_mutex_destroy(&h->mutex);
}
