#include "core/http_queue.h"

#include <string.h>

#include "core/log.h"

#define MOD "http"
#define LOG_BODY_MAX 160 /* request body shown in the log, redacted and cut */

/* FREE and PENDING slots belong to the main thread, RUNNING to the worker,
 * DONE and DELIVERING (its callback is running) to the main thread again. */
enum { SLOT_FREE, SLOT_PENDING, SLOT_RUNNING, SLOT_DONE, SLOT_DELIVERING };

static void lock(struct lw_http_queue *q)
{
	q->sync.lock(q->sync.user);
}

static void unlock(struct lw_http_queue *q)
{
	q->sync.unlock(q->sync.user);
}

/* The slot in this state submitted first (sequence numbers may wrap).
 * Called with the lock held. */
static struct lw_http_slot *oldest(struct lw_http_queue *q, int state)
{
	struct lw_http_slot *best = NULL;
	size_t i;

	for (i = 0; i < LW_HTTP_QUEUE_SLOTS; i++) {
		struct lw_http_slot *s = &q->slots[i];

		if (s->state == state && (!best || (int32_t)(s->seq - best->seq) < 0))
			best = s;
	}
	return best;
}

static bool agent_ok(const char *agent)
{
	size_t i, n;

	if (!agent)
		return false;
	n = strlen(agent);
	if (n == 0 || n >= LW_HTTP_QUEUE_AGENT_MAX)
		return false;
	for (i = 0; i < n; i++) {
		unsigned char c = (unsigned char)agent[i];

		if (c < 0x20 || c == 0x7f)
			return false;
	}
	return true;
}

bool lw_http_queue_init(struct lw_http_queue *q, const struct lw_http_sync *sync,
                        const struct lw_http_config *config)
{
	memset(q, 0, sizeof *q);
	if (!sync || !config || !agent_ok(config->user_agent))
		return false;
	q->sync = *sync;
	memcpy(q->user_agent, config->user_agent, strlen(config->user_agent) + 1);
	q->idle_timeout_ms = config->idle_timeout_ms;
	q->total_timeout_ms = config->total_timeout_ms;
	q->max_response = config->max_response;
	return true;
}

bool lw_http_queue_set_user_agent(struct lw_http_queue *q, const char *user_agent)
{
	if (!agent_ok(user_agent))
		return false;
	lock(q);
	memcpy(q->user_agent, user_agent, strlen(user_agent) + 1);
	unlock(q);
	return true;
}

bool lw_http_queue_submit(struct lw_http_queue *q, const char *url, const char *body,
                          size_t body_len, const char *content_type, lw_http_done_fn done,
                          void *done_user)
{
	struct lw_http_slot *s = NULL;
	size_t url_len, type_len = 0, i;

	if (!url) {
		LW_LOGE(MOD, "request without a URL");
		return false;
	}
	url_len = strlen(url);
	if (url_len >= LW_HTTP_QUEUE_URL_MAX) {
		LW_LOGE(MOD, "URL too long (%lu bytes, at most %u)", (unsigned long)url_len,
		        LW_HTTP_QUEUE_URL_MAX - 1);
		return false;
	}
	if (content_type) {
		type_len = strlen(content_type);
		for (i = 0; i < type_len; i++)
			if ((unsigned char)content_type[i] < 0x20 || content_type[i] == 0x7f)
				break;
		if (type_len >= LW_HTTP_QUEUE_TYPE_MAX || i < type_len) {
			LW_LOGE(MOD, "invalid Content-Type");
			return false;
		}
	}
	if (body && body_len > LW_HTTP_QUEUE_BODY_MAX) {
		LW_LOGE(MOD, "request body too long (%lu bytes, at most %u)", (unsigned long)body_len,
		        LW_HTTP_QUEUE_BODY_MAX);
		return false;
	}

	lock(q);
	if (q->closed) {
		unlock(q);
		LW_LOGW(MOD, "request refused: the queue is closed");
		return false;
	}
	for (i = 0; i < LW_HTTP_QUEUE_SLOTS && !s; i++)
		if (q->slots[i].state == SLOT_FREE)
			s = &q->slots[i];
	if (!s) {
		unlock(q);
		LW_LOGE(MOD, "request refused: %u requests already waiting", LW_HTTP_QUEUE_SLOTS);
		return false;
	}
	memcpy(s->url, url, url_len + 1);
	if (content_type)
		memcpy(s->content_type, content_type, type_len + 1);
	else
		s->content_type[0] = '\0';
	s->is_post = body != NULL;
	s->body_len = body ? body_len : 0;
	if (body_len && body)
		memcpy(s->body, body, body_len);
	s->done = done;
	s->done_user = done_user;
	memset(&s->res, 0, sizeof s->res);
	s->seq = q->next_seq++;
	s->state = SLOT_PENDING;
	q->sync.wake(q->sync.user);
	unlock(q);
	return true;
}

static void log_result(const struct lw_http_slot *s)
{
	char url[LW_HTTP_QUEUE_URL_MAX], body[LOG_BODY_MAX + 1];
	const char *method = s->is_post ? "POST" : "GET";

	lw_http_redact(url, sizeof url, s->url, strlen(s->url));
	body[0] = '\0';
	if (s->is_post)
		lw_http_redact(body, sizeof body, s->body, s->body_len);

	if (s->res.error)
		LW_LOGW(MOD, "%s %s%s%s -> %s (%lu ms)", method, url, *body ? " " : "", body,
		        s->res.error, (unsigned long)s->res.elapsed_ms);
	else
		LW_LOGI(MOD, "%s %s%s%s -> %d, %lu bytes (%lu ms)", method, url, *body ? " " : "",
		        body, s->res.status, (unsigned long)s->res.body_len,
		        (unsigned long)s->res.elapsed_ms);
}

size_t lw_http_queue_room(struct lw_http_queue *q)
{
	size_t i, n = 0;

	lock(q);
	if (!q->closed)
		for (i = 0; i < LW_HTTP_QUEUE_SLOTS; i++)
			if (q->slots[i].state == SLOT_FREE)
				n++;
	unlock(q);
	return n;
}

bool lw_http_queue_is_closed(struct lw_http_queue *q)
{
	bool closed;

	lock(q);
	closed = q->closed;
	unlock(q);
	return closed;
}

size_t lw_http_queue_poll(struct lw_http_queue *q)
{
	struct lw_http_slot *s;
	size_t count = 0;

	for (;;) {
		lock(q);
		s = oldest(q, SLOT_DONE);
		if (s)
			s->state = SLOT_DELIVERING; /* a nested poll skips it */
		unlock(q);
		if (!s)
			break;
		log_result(s);
		if (s->done)
			s->done(s->done_user, &s->res);
		lw_http_response_free(&s->res);
		/* The request held the password or the token: not left in a free slot. */
		lw_http_wipe(s->url, sizeof s->url);
		lw_http_wipe(s->body, s->body_len);
		lock(q);
		s->state = SLOT_FREE;
		unlock(q);
		count++;
	}
	return count;
}

void lw_http_queue_close(struct lw_http_queue *q)
{
	size_t i;

	lock(q);
	q->closed = true;
	for (i = 0; i < LW_HTTP_QUEUE_SLOTS; i++) {
		struct lw_http_slot *s = &q->slots[i];

		if (s->state == SLOT_PENDING) {
			memset(&s->res, 0, sizeof s->res);
			s->res.error = "cancelled";
			s->state = SLOT_DONE;
		}
	}
	q->sync.wake(q->sync.user);
	unlock(q);
}

static bool queue_closed(void *user)
{
	struct lw_http_queue *q = user;
	bool closed;

	lock(q);
	closed = q->closed;
	unlock(q);
	return closed;
}

void lw_http_queue_run(struct lw_http_queue *q, const struct lw_net_ops *net)
{
	struct lw_http_slot *s;
	struct lw_http_request req;
	struct lw_http_response res;
	char agent[LW_HTTP_QUEUE_AGENT_MAX]; /* the main thread may change q's */

	for (;;) {
		s = NULL;
		lock(q);
		while (!q->closed && !(s = oldest(q, SLOT_PENDING)))
			q->sync.wait(q->sync.user);
		if (q->closed) {
			unlock(q);
			return;
		}
		s->state = SLOT_RUNNING;
		memcpy(agent, q->user_agent, sizeof agent);
		unlock(q);

		/* A running slot belongs to the worker: the main thread only
		 * looks at free and finished ones. */
		/* Only with a log lock: this is the worker thread. */
		if (lw_log_has_lock() && lw_log_enabled(MOD, 'D')) {
			char url[LW_HTTP_QUEUE_URL_MAX];

			lw_http_redact(url, sizeof url, s->url, strlen(s->url));
			LW_LOGD(MOD, "%s %s: started (worker)", s->is_post ? "POST" : "GET", url);
		}
		memset(&req, 0, sizeof req);
		req.url = s->url;
		req.body = s->is_post ? s->body : NULL;
		req.body_len = s->body_len;
		req.content_type = s->content_type[0] ? s->content_type : NULL;
		req.user_agent = agent;
		req.idle_timeout_ms = q->idle_timeout_ms;
		req.total_timeout_ms = q->total_timeout_ms;
		req.max_response = q->max_response;
		req.should_stop = queue_closed;
		req.stop_user = q;
		lw_http_perform(net, &req, &res);

		lock(q);
		s->res = res;
		s->state = SLOT_DONE;
		unlock(q);
	}
}
