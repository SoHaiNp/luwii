#include "core/http_client.h"

#include <stdlib.h>
#include <string.h>

/* Pause after "try again", so a socket layer that does not wait by itself
 * does not turn the loop into a busy spin. */
#define AGAIN_SLEEP_MS 2

struct transfer {
	const struct lw_net_ops *net;
	const struct lw_http_request *req;
	unsigned timeout_ms, total_ms;
	uint32_t start, last_progress;
};

static bool stopped(const struct lw_http_request *req)
{
	return req->should_stop && req->should_stop(req->stop_user);
}

static bool never_stop(void *user)
{
	(void)user;
	return false;
}

static uint32_t now(const struct transfer *t)
{
	return t->net->clock_ms(t->net->user);
}

/* false, with *error set, when the request must end now. Unsigned
 * subtraction: right across the clock's wrap-around. */
static bool may_go_on(const struct transfer *t, const char **error)
{
	uint32_t at = now(t);

	if (stopped(t->req)) {
		*error = "cancelled";
		return false;
	}
	if ((uint32_t)(at - t->last_progress) >= t->timeout_ms ||
	    (uint32_t)(at - t->start) >= t->total_ms) {
		*error = "timed out";
		return false;
	}
	return true;
}

/* After LW_NET_AGAIN. */
static bool wait_more(struct transfer *t, const char **error)
{
	if (!may_go_on(t, error))
		return false;
	t->net->sleep_ms(t->net->user, AGAIN_SLEEP_MS);
	return true;
}

bool lw_http_perform(const struct lw_net_ops *net, const struct lw_http_request *req,
                     struct lw_http_response *res)
{
	struct lw_http_url url;
	struct lw_http_parser parser;
	struct transfer t;
	char *request = NULL, *chunk = NULL;
	size_t request_len = 0, sent = 0;
	long handle = LW_NET_ERROR, n;
	enum lw_http_parse state = LW_HTTP_PARSE_MORE;
	const char *error = NULL;
	const char *agent = req->user_agent ? req->user_agent : "";
	uint32_t start;

	memset(res, 0, sizeof *res);
	if (net->prepare && !net->prepare(net->user)) {
		res->error = stopped(req) ? "cancelled" : "could not connect";
		return false;
	}
	t.net = net;
	t.req = req;
	t.timeout_ms = req->idle_timeout_ms ? req->idle_timeout_ms : LW_HTTP_DEFAULT_IDLE_TIMEOUT_MS;
	t.total_ms = req->total_timeout_ms ? req->total_timeout_ms : LW_HTTP_DEFAULT_TOTAL_TIMEOUT_MS;
	start = t.start = t.last_progress = now(&t);
	lw_http_parser_init(&parser, req->max_response ? req->max_response : LW_HTTP_DEFAULT_MAX_RESPONSE);

	if (!req->url || !lw_http_parse_url(req->url, &url)) {
		error = "invalid URL (only http:// is supported)";
		goto out;
	}
	request_len = lw_http_format_request(NULL, 0, &url, agent, req->content_type,
	                                     req->body, req->body_len);
	if (request_len == 0) {
		error = "invalid header value";
		goto out;
	}
	request = malloc(request_len + 1);
	chunk = malloc(LW_HTTP_RECV_CHUNK);
	if (!request || !chunk) {
		error = "out of memory";
		goto out;
	}
	lw_http_format_request(request, request_len + 1, &url, agent, req->content_type,
	                       req->body, req->body_len);

	if (stopped(req)) {
		error = "cancelled";
		goto out;
	}
	handle = net->connect(net->user, url.host, url.port,
	                      t.timeout_ms < t.total_ms ? t.timeout_ms : t.total_ms,
	                      req->should_stop ? req->should_stop : never_stop, req->stop_user);
	if (handle < 0) {
		handle = LW_NET_ERROR;
		error = stopped(req) ? "cancelled" : "could not connect";
		goto out;
	}
	t.last_progress = now(&t);

	while (sent < request_len) {
		n = net->send(net->user, handle, request + sent, request_len - sent);
		if (n > 0 && (size_t)n <= request_len - sent) {
			sent += (size_t)n;
			t.last_progress = now(&t);
		} else if (n == LW_NET_AGAIN) {
			if (!wait_more(&t, &error))
				goto out;
		} else {
			error = "send failed";
			goto out;
		}
	}

	while (state == LW_HTTP_PARSE_MORE) {
		if (!may_go_on(&t, &error))
			goto out;
		n = net->recv(net->user, handle, chunk, LW_HTTP_RECV_CHUNK);
		if (n > 0 && (size_t)n <= LW_HTTP_RECV_CHUNK) {
			state = lw_http_parser_feed(&parser, chunk, (size_t)n);
			t.last_progress = now(&t);
		} else if (n == 0) {
			state = lw_http_parser_end(&parser);
		} else if (n == LW_NET_AGAIN) {
			if (!wait_more(&t, &error))
				goto out;
		} else {
			error = "receive failed";
			goto out;
		}
	}
	if (state == LW_HTTP_PARSE_ERROR) {
		error = parser.error;
		goto out;
	}
	res->body = parser.body;
	res->body_len = parser.body_len;
	parser.body = NULL;

out:
	if (handle >= 0)
		net->close(net->user, handle);
	if (request)
		lw_http_wipe(request, request_len + 1); /* it holds the password or token */
	free(request);
	free(chunk);
	res->status = error ? 0 : parser.status;
	lw_http_parser_free(&parser);
	res->error = error;
	res->elapsed_ms = now(&t) - start;
	return error == NULL;
}

void lw_http_response_free(struct lw_http_response *res)
{
	free(res->body);
	res->body = NULL;
	res->body_len = 0;
}
