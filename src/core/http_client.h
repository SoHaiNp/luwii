/* One blocking HTTP request over the platform's TCP sockets. Blocks for as
 * long as the transfer takes: call it from a worker thread (http_queue.h),
 * never from the frame path.
 *
 * The platform supplies the sockets through struct lw_net_ops (Linux: POSIX
 * sockets; Wii: libogc's net_* calls, with its own DNS retries). The rules
 * of reading and waiting are shared:
 *   - never asks recv for more than LW_HTTP_RECV_CHUNK (48 KB);
 *   - "try again" (EAGAIN) from send or recv is retried, not an error;
 *   - gives up after idle_timeout_ms without progress, and after
 *     total_timeout_ms in all (a server that sends a byte now and then
 *     must not hold the queue forever).
 */
#ifndef LUWII_CORE_HTTP_CLIENT_H
#define LUWII_CORE_HTTP_CLIENT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/http.h"

#define LW_NET_ERROR (-1L) /* the connection failed: give up */
#define LW_NET_AGAIN (-2L) /* nothing could be sent or received yet: retry */

#define LW_HTTP_DEFAULT_IDLE_TIMEOUT_MS 15000u
#define LW_HTTP_DEFAULT_TOTAL_TIMEOUT_MS 60000u
#define LW_HTTP_DEFAULT_MAX_RESPONSE (4u * 1024u * 1024u)

struct lw_net_ops {
	void *user;
	/* Resolves host (IPv4) and opens a TCP connection. The connection
	 * attempt, over all the addresses the name resolves to, ends after
	 * timeout_ms, or soon after stop(stop_user) returns true (stop may be
	 * NULL); name resolution itself may not be interruptible. Returns a
	 * handle >= 0, or LW_NET_ERROR. */
	long (*connect)(void *user, const char *host, unsigned port, unsigned timeout_ms,
	                bool (*stop)(void *stop_user), void *stop_user);
	/* Bytes sent (> 0), LW_NET_AGAIN or LW_NET_ERROR. */
	long (*send)(void *user, long handle, const void *data, size_t len);
	/* Bytes received (> 0), 0 when the peer closed the connection,
	 * LW_NET_AGAIN or LW_NET_ERROR. len is never above LW_HTTP_RECV_CHUNK.
	 * May wait a little (up to ~100 ms) for data before LW_NET_AGAIN. */
	long (*recv)(void *user, long handle, void *buf, size_t len);
	void (*close)(void *user, long handle);
	uint32_t (*clock_ms)(void *user); /* any monotonic millisecond clock */
	void (*sleep_ms)(void *user, unsigned ms);
	/* May be NULL. Called first, before the request's timeouts start: the
	 * network made ready (the Wii brings it up again after a failure, #92,
	 * which may take ~30 s that must not count against the request).
	 * false: the request fails with "could not connect". */
	bool (*prepare)(void *user);
};

struct lw_http_request {
	const char *url;          /* "http://..." */
	const char *body;         /* NULL: GET; otherwise POST with body_len bytes */
	size_t body_len;
	const char *content_type; /* NULL: application/x-www-form-urlencoded */
	const char *user_agent;   /* required */
	unsigned idle_timeout_ms;  /* 0: LW_HTTP_DEFAULT_IDLE_TIMEOUT_MS */
	unsigned total_timeout_ms; /* 0: LW_HTTP_DEFAULT_TOTAL_TIMEOUT_MS */
	size_t max_response;       /* largest body accepted; 0: LW_HTTP_DEFAULT_MAX_RESPONSE */
	/* Checked between socket calls and while connecting; true abandons
	 * the request with the error "cancelled". May be NULL. */
	bool (*should_stop)(void *user);
	void *stop_user;
};

struct lw_http_response {
	int status;         /* HTTP status (200, 404...); always 0 on error,
	                     * even if a status line arrived before it */
	char *body;         /* malloc'd, NUL-terminated; NULL on error */
	size_t body_len;
	const char *error;  /* NULL on success; static text otherwise */
	uint32_t elapsed_ms;
};

/* true when a complete response arrived (any status: a 404 is a response).
 * Otherwise res->error says why. Free with lw_http_response_free. */
bool lw_http_perform(const struct lw_net_ops *net, const struct lw_http_request *req,
                     struct lw_http_response *res);
void lw_http_response_free(struct lw_http_response *res);

#endif
