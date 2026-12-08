/* Runs HTTP requests outside the frame path: the main thread submits a
 * request and gets its answer later, through a callback, on the main thread
 * again. A worker thread does the (blocking) transfers.
 *
 *   main thread                      worker thread
 *   lw_http_queue_submit(...)  --->  lw_http_queue_run(q, net)
 *   lw_http_queue_poll(q)      <---    (one lw_http_perform per request)
 *     calls the callbacks
 *
 * Submitting copies the URL and body into a fixed slot: nothing allocates on
 * the main thread, and nothing waits for the network. Requests run one at a
 * time, oldest first; answers are delivered in the same order.
 *
 * The platform supplies the thread and the locking (struct lw_http_sync:
 * pthreads on Linux, LWP on the Wii) and the sockets (struct lw_net_ops).
 * Each finished request is logged by poll, on the main thread, with
 * credentials redacted. With debug on for "http", the worker logs too, if
 * the platform installed a log lock (lw_log_set_lock) before starting it;
 * without one it stays silent.
 *
 * Shutting down: stop the worker (which delivers the cancelled answers)
 * before destroying whatever the callbacks point to (rc_client).
 */
#ifndef LUWII_CORE_HTTP_QUEUE_H
#define LUWII_CORE_HTTP_QUEUE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/http_client.h"

#define LW_HTTP_QUEUE_SLOTS 8
#define LW_HTTP_QUEUE_URL_MAX 512
#define LW_HTTP_QUEUE_BODY_MAX 4096
#define LW_HTTP_QUEUE_AGENT_MAX 160
#define LW_HTTP_QUEUE_TYPE_MAX 64

/* res is valid during the call only (copy what is needed). On failure
 * res->error says why: "cancelled" when the queue closed first. */
typedef void (*lw_http_done_fn)(void *user, const struct lw_http_response *res);

/* A mutex and a condition variable. lock/unlock are never nested. wait is
 * called with the lock held, releases it while waiting and holds it again
 * on return (spurious wake-ups are fine). wake is called with the lock held
 * and must wake the worker blocked in wait. */
struct lw_http_sync {
	void *user;
	void (*lock)(void *user);
	void (*unlock)(void *user);
	void (*wait)(void *user);
	void (*wake)(void *user);
};

struct lw_http_config {
	const char *user_agent;   /* "LuWii/<version> (<platform>) ..." */
	unsigned idle_timeout_ms;  /* 0: LW_HTTP_DEFAULT_IDLE_TIMEOUT_MS */
	unsigned total_timeout_ms; /* 0: LW_HTTP_DEFAULT_TOTAL_TIMEOUT_MS */
	size_t max_response;       /* 0: LW_HTTP_DEFAULT_MAX_RESPONSE */
};

struct lw_http_slot {
	int state;
	uint32_t seq;
	bool is_post;
	size_t body_len;
	lw_http_done_fn done;
	void *done_user;
	struct lw_http_response res;
	char content_type[LW_HTTP_QUEUE_TYPE_MAX]; /* "" = form */
	char url[LW_HTTP_QUEUE_URL_MAX];
	char body[LW_HTTP_QUEUE_BODY_MAX];
};

struct lw_http_queue {
	struct lw_http_sync sync;
	char user_agent[LW_HTTP_QUEUE_AGENT_MAX];
	unsigned idle_timeout_ms, total_timeout_ms;
	size_t max_response;
	uint32_t next_seq;
	bool closed;
	struct lw_http_slot slots[LW_HTTP_QUEUE_SLOTS];
};

/* false if the user agent is missing, too long or holds a control
 * character. */
bool lw_http_queue_init(struct lw_http_queue *q, const struct lw_http_sync *sync,
                        const struct lw_http_config *config);

/* Main thread: the user agent of the requests the worker starts from now
 * on (one program holds several cores, #115: it names the game's). false,
 * and nothing changes, if it is missing, too long or holds a control
 * character. */
bool lw_http_queue_set_user_agent(struct lw_http_queue *q, const char *user_agent);

/* Main thread. body NULL: GET; otherwise POST of body_len bytes, of
 * content_type (NULL: application/x-www-form-urlencoded).
 *
 * true: done will be called exactly once, from a later lw_http_queue_poll.
 * false, with a log line: the request was refused (queue closed or full, a
 * part too long, a control character in content_type) and done will NOT be
 * called: the caller reports the failure itself. */
bool lw_http_queue_submit(struct lw_http_queue *q, const char *url, const char *body,
                          size_t body_len, const char *content_type, lw_http_done_fn done,
                          void *done_user);

/* Main thread: how many requests submit would accept now (free slots); 0
 * when the queue is closed. */
size_t lw_http_queue_room(struct lw_http_queue *q);
bool lw_http_queue_is_closed(struct lw_http_queue *q);

/* Main thread: calls the callbacks of finished requests, oldest first, and
 * logs each one. Never waits for the network, but the callbacks may do real
 * work (rc_client parses the answer): call it between frames, outside
 * retro_run. Returns how many it delivered. A callback may submit new
 * requests and may call lw_http_queue_close; a nested poll from a callback
 * skips the answer being delivered. */
size_t lw_http_queue_poll(struct lw_http_queue *q);

/* Main thread: refuses new requests and ends the waiting ones with
 * "cancelled"; a request in progress stops within ~100 ms (or when name
 * resolution, which cannot be interrupted, returns). The
 * worker's lw_http_queue_run then returns. Deliver the cancelled answers
 * with lw_http_queue_poll (after joining the worker, so none is missed). */
void lw_http_queue_close(struct lw_http_queue *q);

/* Worker thread: runs requests until the queue closes. */
void lw_http_queue_run(struct lw_http_queue *q, const struct lw_net_ops *net);

#endif
