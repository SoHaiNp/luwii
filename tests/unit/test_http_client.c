/* Unit tests for src/core/http_client.c and src/core/http_queue.c, over a
 * scripted fake socket layer: no network. They check the socket rules (no
 * read above 48 KB, "try again" retried, idle timeout), the request sent,
 * and that the queue delivers answers in order and keeps secrets out of the
 * log. Run by `make test`. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/http_client.h"
#include "core/http_queue.h"
#include "core/log.h"

static int failures;

#define CHECK(cond)                                                          \
	do {                                                                 \
		if (!(cond)) {                                               \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
			        __LINE__, #cond);                            \
			failures++;                                          \
		}                                                            \
	} while (0)

/* ---- the fake socket layer ----------------------------------------------- */

#define AGAIN 0 /* in a recv pattern: answer LW_NET_AGAIN */

struct fake {
	/* What the "server" answers, on every connection. */
	const char *response;
	size_t response_len, pos;
	/* recv answers in turn (cycling): AGAIN, or at most that many bytes. */
	const size_t *pattern;
	size_t pattern_len, call;
	int recv_error;      /* answer LW_NET_ERROR instead of 0 at the end */
	int never_data;      /* recv always answers "try again" */
	int connect_fails;
	int connect_hangs;   /* connect waits until should_stop */
	size_t send_max;     /* bytes accepted per send (0: all) */
	int send_again;      /* every other send answers "try again" */
	unsigned stop_after; /* should_stop is true from this call on (0: never) */

	/* What happened. */
	char sent[8192];
	size_t sent_len, max_recv_asked;
	unsigned connects, closes, sends, stop_calls;
	uint32_t clock;
};

static long fake_connect(void *user, const char *host, unsigned port, unsigned timeout_ms,
                         bool (*stop)(void *stop_user), void *stop_user)
{
	struct fake *f = user;

	(void)host;
	(void)port;
	(void)timeout_ms;
	/* A connection that never completes: only stop ends it. */
	if (f->connect_hangs) {
		while (!stop(stop_user))
			f->clock += 100;
		return LW_NET_ERROR;
	}
	if (f->connect_fails)
		return LW_NET_ERROR;
	f->connects++;
	f->pos = 0;
	f->sent_len = 0;
	return 7;
}

static long fake_send(void *user, long handle, const void *data, size_t len)
{
	struct fake *f = user;

	CHECK(handle == 7);
	if (f->send_again && f->sends++ % 2 == 0)
		return LW_NET_AGAIN;
	if (f->send_max && len > f->send_max)
		len = f->send_max;
	if (len > sizeof f->sent - f->sent_len)
		len = sizeof f->sent - f->sent_len;
	memcpy(f->sent + f->sent_len, data, len);
	f->sent_len += len;
	return (long)len;
}

static long fake_recv(void *user, long handle, void *buf, size_t len)
{
	struct fake *f = user;
	size_t want, left = f->response_len - f->pos;

	CHECK(handle == 7);
	if (len > f->max_recv_asked)
		f->max_recv_asked = len;
	if (f->never_data)
		return LW_NET_AGAIN;
	want = f->pattern_len ? f->pattern[f->call++ % f->pattern_len] : len;
	if (want == AGAIN)
		return LW_NET_AGAIN;
	if (left == 0)
		return f->recv_error ? LW_NET_ERROR : 0;
	if (want > len)
		want = len;
	if (want > left)
		want = left;
	memcpy(buf, f->response + f->pos, want);
	f->pos += want;
	return (long)want;
}

static void fake_close(void *user, long handle)
{
	struct fake *f = user;

	CHECK(handle == 7);
	f->closes++;
}

static uint32_t fake_clock(void *user)
{
	return ((struct fake *)user)->clock;
}

static void fake_sleep(void *user, unsigned ms)
{
	((struct fake *)user)->clock += ms;
}

static bool fake_should_stop(void *user)
{
	struct fake *f = user;

	f->stop_calls++;
	return f->stop_after && f->stop_calls >= f->stop_after;
}

static struct lw_net_ops fake_ops(struct fake *f)
{
	struct lw_net_ops ops;

	ops.user = f;
	ops.connect = fake_connect;
	ops.send = fake_send;
	ops.recv = fake_recv;
	ops.close = fake_close;
	ops.clock_ms = fake_clock;
	ops.sleep_ms = fake_sleep;
	ops.prepare = NULL;
	return ops;
}

static void fake_serve(struct fake *f, const char *response, size_t len)
{
	memset(f, 0, sizeof *f);
	f->response = response;
	f->response_len = len;
	f->clock = 0xFFFFF000u; /* near the wrap-around, on purpose */
}

static struct lw_http_request get_request(const char *url)
{
	struct lw_http_request req;

	memset(&req, 0, sizeof req);
	req.url = url;
	req.user_agent = "LuWii/0 (test)";
	return req;
}

/* ---- lw_http_perform ----------------------------------------------------- */

static const char OK_11[] = "HTTP/1.1 200 OK\r\nContent-Length: 11\r\n\r\nhello world";

static void test_get(void)
{
	static const size_t pattern[] = { 1, AGAIN, 3, AGAIN, AGAIN, 100 };
	static const char want_sent[] =
		"GET /dorequest.php?r=x HTTP/1.1\r\nHost: retroachievements.org\r\n"
		"User-Agent: LuWii/0 (test)\r\nAccept: */*\r\nConnection: close\r\n\r\n";
	struct fake f;
	struct lw_net_ops ops;
	struct lw_http_request req = get_request("http://retroachievements.org/dorequest.php?r=x");
	struct lw_http_response res;

	fake_serve(&f, OK_11, strlen(OK_11));
	f.pattern = pattern;
	f.pattern_len = sizeof pattern / sizeof *pattern;
	ops = fake_ops(&f);
	CHECK(lw_http_perform(&ops, &req, &res));
	CHECK(res.error == NULL && res.status == 200);
	CHECK(res.body && res.body_len == 11 && strcmp(res.body, "hello world") == 0);
	CHECK(f.sent_len == strlen(want_sent) && memcmp(f.sent, want_sent, f.sent_len) == 0);
	CHECK(f.connects == 1 && f.closes == 1);
	CHECK(f.max_recv_asked == LW_HTTP_RECV_CHUNK);
	lw_http_response_free(&res);
	CHECK(res.body == NULL);
}

static void test_big_chunked(void)
{
	/* 300 KB in chunks of 70000 (bigger than one read) and smaller ones. */
	static const size_t pattern[] = { 48 * 1024, 70000, 1, AGAIN, 5000 };
	const size_t total = 300 * 1024, chunk = 70000;
	size_t cap = total + 4096, len = 0, done = 0, n, i;
	char *text = malloc(cap), *want = malloc(total);
	struct fake f;
	struct lw_net_ops ops;
	struct lw_http_request req = get_request("http://h/big");
	struct lw_http_response res;

	if (!text || !want) {
		CHECK(!"out of memory");
		free(text);
		free(want);
		return;
	}
	for (i = 0; i < total; i++)
		want[i] = (char)('A' + (i * 7) % 26);
	len += (size_t)sprintf(text, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n");
	while (done < total) {
		n = total - done < chunk ? total - done : chunk;
		len += (size_t)sprintf(text + len, "%lx\r\n", (unsigned long)n);
		memcpy(text + len, want + done, n);
		len += n;
		memcpy(text + len, "\r\n", 2);
		len += 2;
		done += n;
	}
	len += (size_t)sprintf(text + len, "0\r\n\r\n");

	fake_serve(&f, text, len);
	f.pattern = pattern;
	f.pattern_len = sizeof pattern / sizeof *pattern;
	ops = fake_ops(&f);
	CHECK(lw_http_perform(&ops, &req, &res));
	CHECK(res.status == 200 && res.body_len == total && res.body && memcmp(res.body, want, total) == 0);
	CHECK(f.max_recv_asked <= 48 * 1024);
	lw_http_response_free(&res);
	free(text);
	free(want);
}

static void test_post(void)
{
	struct fake f;
	struct lw_net_ops ops;
	struct lw_http_request req = get_request("http://h:8080/dorequest.php");
	struct lw_http_response res;
	static const char body[] = "r=login2&u=a&p=b";
	static const char want_sent[] =
		"POST /dorequest.php HTTP/1.1\r\nHost: h:8080\r\nUser-Agent: LuWii/0 (test)\r\n"
		"Accept: */*\r\nConnection: close\r\nContent-Type: application/x-www-form-urlencoded\r\n"
		"Content-Length: 16\r\n\r\nr=login2&u=a&p=b";

	fake_serve(&f, OK_11, strlen(OK_11));
	f.send_max = 7;
	f.send_again = 1;
	ops = fake_ops(&f);
	req.body = body;
	req.body_len = strlen(body);
	CHECK(lw_http_perform(&ops, &req, &res));
	CHECK(f.sent_len == strlen(want_sent) && memcmp(f.sent, want_sent, f.sent_len) == 0);
	lw_http_response_free(&res);
}

static void test_timeouts(void)
{
	/* 100 "try again" between bytes: 200 ms of waiting per byte, 10 s in all,
	 * but never 1 s without progress, so it finishes. */
	size_t pattern[101];
	static const char slow[] = "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nslow";
	struct fake f;
	struct lw_net_ops ops;
	struct lw_http_request req = get_request("http://h/");
	struct lw_http_response res;
	size_t i;

	for (i = 0; i < 100; i++)
		pattern[i] = AGAIN;
	pattern[100] = 1;
	req.idle_timeout_ms = 1000;

	fake_serve(&f, slow, strlen(slow));
	f.pattern = pattern;
	f.pattern_len = 101;
	ops = fake_ops(&f);
	CHECK(lw_http_perform(&ops, &req, &res));
	CHECK(res.status == 200 && res.body && strcmp(res.body, "slow") == 0);
	CHECK(res.elapsed_ms > 1000); /* longer than the idle timeout in all */
	lw_http_response_free(&res);

	/* Negative control: no data at all times out after the idle timeout. */
	fake_serve(&f, slow, strlen(slow));
	f.never_data = 1;
	ops = fake_ops(&f);
	CHECK(!lw_http_perform(&ops, &req, &res));
	CHECK(res.error && strcmp(res.error, "timed out") == 0 && res.body == NULL);
	CHECK(res.elapsed_ms >= 1000 && res.elapsed_ms < 1100);
	CHECK(f.closes == 1);

	/* Progress now and then, but too slow in all: the total timeout ends
	 * it, so one server cannot hold the queue. */
	fake_serve(&f, slow, strlen(slow));
	f.pattern = pattern;
	f.pattern_len = 101;
	ops = fake_ops(&f);
	req.total_timeout_ms = 3000;
	CHECK(!lw_http_perform(&ops, &req, &res));
	CHECK(res.error && strcmp(res.error, "timed out") == 0 && res.status == 0);
	CHECK(res.elapsed_ms >= 3000 && res.elapsed_ms < 3300);
}

/* #92: the platform's prepare (the Wii bringing its network up again) runs
 * before the request's timeouts start: a 70 s bring-up does not use up the
 * 60 s total; one that fails ends the request before any connect. */
static int prepare_result;
static struct fake *prepare_fake;

static bool slow_prepare(void *user)
{
	(void)user;
	prepare_fake->clock += 70000;
	return prepare_result;
}

static void test_prepare(void)
{
	struct fake f;
	struct lw_net_ops ops;
	struct lw_http_request req = get_request("http://h/");
	struct lw_http_response res;

	fake_serve(&f, OK_11, strlen(OK_11));
	ops = fake_ops(&f);
	ops.prepare = slow_prepare;
	prepare_fake = &f;
	prepare_result = 1;
	req.total_timeout_ms = 60000;
	CHECK(lw_http_perform(&ops, &req, &res));
	CHECK(res.error == NULL && res.status == 200 && res.elapsed_ms < 60000);
	CHECK(f.connects == 1);
	lw_http_response_free(&res);

	fake_serve(&f, OK_11, strlen(OK_11));
	ops = fake_ops(&f);
	ops.prepare = slow_prepare;
	prepare_result = 0;
	CHECK(!lw_http_perform(&ops, &req, &res));
	CHECK(res.error && strcmp(res.error, "could not connect") == 0 && res.body == NULL);
	CHECK(f.connects == 0 && f.closes == 0);
}

static void test_failures(void)
{
	static const char short_body[] = "HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nhello";
	static const char not_found[] = "HTTP/1.1 404 Not Found\r\nContent-Length: 4\r\n\r\nnope";
	struct fake f;
	struct lw_net_ops ops;
	struct lw_http_request req = get_request("http://h/");
	struct lw_http_response res;

	fake_serve(&f, OK_11, strlen(OK_11));
	f.connect_fails = 1;
	ops = fake_ops(&f);
	CHECK(!lw_http_perform(&ops, &req, &res));
	CHECK(res.error && strcmp(res.error, "could not connect") == 0 && f.closes == 0);

	fake_serve(&f, short_body, strlen(short_body));
	ops = fake_ops(&f);
	CHECK(!lw_http_perform(&ops, &req, &res));
	CHECK(res.error && strcmp(res.error, "connection closed before the response ended") == 0);
	/* A status line arrived, but an error must not look like a 200. */
	CHECK(res.status == 0 && res.body == NULL && f.closes == 1);

	fake_serve(&f, short_body, strlen(short_body));
	f.recv_error = 1;
	ops = fake_ops(&f);
	CHECK(!lw_http_perform(&ops, &req, &res));
	CHECK(res.error && strcmp(res.error, "receive failed") == 0);

	/* A 404 is a complete response, not a failure. */
	fake_serve(&f, not_found, strlen(not_found));
	ops = fake_ops(&f);
	CHECK(lw_http_perform(&ops, &req, &res));
	CHECK(res.status == 404 && res.body && strcmp(res.body, "nope") == 0);
	lw_http_response_free(&res);

	fake_serve(&f, OK_11, strlen(OK_11));
	ops = fake_ops(&f);
	req.max_response = 5;
	CHECK(!lw_http_perform(&ops, &req, &res));
	CHECK(res.error && strcmp(res.error, "response too large") == 0);
	req.max_response = 0;

	/* Refused before any connection. */
	fake_serve(&f, OK_11, strlen(OK_11));
	ops = fake_ops(&f);
	req.url = "https://retroachievements.org/";
	CHECK(!lw_http_perform(&ops, &req, &res));
	CHECK(res.error && strstr(res.error, "only http://") != NULL);
	req.url = "http://h/";
	req.user_agent = "UA\r\nX-Evil: 1";
	CHECK(!lw_http_perform(&ops, &req, &res));
	CHECK(res.error && strcmp(res.error, "invalid header value") == 0);
	CHECK(f.connects == 0);

	/* Cancelled half-way. */
	req = get_request("http://h/");
	fake_serve(&f, OK_11, strlen(OK_11));
	f.never_data = 1;
	f.stop_after = 5;
	ops = fake_ops(&f);
	req.should_stop = fake_should_stop;
	req.stop_user = &f;
	CHECK(!lw_http_perform(&ops, &req, &res));
	CHECK(res.error && strcmp(res.error, "cancelled") == 0 && f.closes == 1);

	/* Cancelled while connecting. */
	fake_serve(&f, OK_11, strlen(OK_11));
	f.connect_hangs = 1;
	f.stop_after = 3;
	ops = fake_ops(&f);
	CHECK(!lw_http_perform(&ops, &req, &res));
	CHECK(res.error && strcmp(res.error, "cancelled") == 0 && f.closes == 0);
}

/* ---- the queue (single thread: the fake sync never really waits) ---------- */

struct fake_sync {
	struct lw_http_queue *q;
	int depth, nested, wakes;
};

static void sync_lock(void *user)
{
	struct fake_sync *s = user;

	if (s->depth++ != 0)
		s->nested = 1;
}

static void sync_unlock(void *user)
{
	((struct fake_sync *)user)->depth--;
}

/* The worker found nothing to do: here that means "the main thread closed
 * the queue", so lw_http_queue_run returns instead of waiting forever. */
static void sync_wait(void *user)
{
	struct fake_sync *s = user;

	CHECK(s->depth == 1);
	s->q->closed = true;
}

static void sync_wake(void *user)
{
	struct fake_sync *s = user;

	CHECK(s->depth == 1);
	s->wakes++;
}

static struct lw_http_sync make_sync(struct fake_sync *s, struct lw_http_queue *q)
{
	struct lw_http_sync sync;

	memset(s, 0, sizeof *s);
	s->q = q;
	sync.user = s;
	sync.lock = sync_lock;
	sync.unlock = sync_unlock;
	sync.wait = sync_wait;
	sync.wake = sync_wake;
	return sync;
}

static char log_text[8192];

static void log_sink(void *user, const char *line)
{
	(void)user;
	strncat(log_text, line, sizeof log_text - strlen(log_text) - 2);
	strcat(log_text, "\n");
}

struct answer {
	int order;
	int status;
	char body[32];
	char error[64];
};

static struct answer answers[16];
static int answer_count;

static void on_done(void *user, const struct lw_http_response *res)
{
	struct answer *a = &answers[answer_count];

	if (answer_count >= 16)
		return;
	a->order = (int)(size_t)user;
	a->status = res->status;
	snprintf(a->body, sizeof a->body, "%s", res->body ? res->body : "");
	snprintf(a->error, sizeof a->error, "%s", res->error ? res->error : "");
	answer_count++;
}

static void test_queue(void)
{
	static struct lw_http_queue q;
	struct fake_sync fs;
	struct lw_http_sync sync = make_sync(&fs, &q);
	struct lw_http_config config = { "LuWii/0 (test)", 0, 0, 0 };
	struct lw_http_config bad = { "", 0, 0, 0 };
	struct fake f;
	struct lw_net_ops ops;
	static const char login[] = "r=login2&u=Luiz&p=hunter2";
	char long_url[LW_HTTP_QUEUE_URL_MAX + 10];
	static char long_body[LW_HTTP_QUEUE_BODY_MAX + 1];
	int i;

	CHECK(!lw_http_queue_init(&q, &sync, &bad));
	bad.user_agent = "UA\n";
	CHECK(!lw_http_queue_init(&q, &sync, &bad));
	CHECK(lw_http_queue_init(&q, &sync, &config));

	log_text[0] = '\0';
	lw_log_init(NULL, log_sink, NULL);
	answer_count = 0;
	/* Sequence numbers about to wrap: the order must survive it. */
	q.next_seq = 0xFFFFFFFFu - 1;
	CHECK(lw_http_queue_submit(&q, "http://h/a", NULL, 0, NULL, on_done, (void *)0));
	CHECK(lw_http_queue_submit(&q, "http://h/dorequest.php", login, strlen(login), NULL, on_done, (void *)1));
	CHECK(lw_http_queue_submit(&q, "https://h/c", NULL, 0, NULL, on_done, (void *)2));
	CHECK(fs.wakes == 3);
	CHECK(lw_http_queue_poll(&q) == 0); /* nothing has run yet */

	fake_serve(&f, OK_11, strlen(OK_11));
	ops = fake_ops(&f);
	lw_http_queue_run(&q, &ops); /* runs the three, then "waits": closed */
	CHECK(f.connects == 2);       /* the https one never connects */
	CHECK(strstr(f.sent, "p=hunter2") != NULL); /* the server gets the real body */

	CHECK(lw_http_queue_poll(&q) == 3);
	CHECK(answer_count == 3);
	for (i = 0; i < answer_count && i < 3; i++)
		CHECK(answers[i].order == i);
	CHECK(answers[0].status == 200 && strcmp(answers[0].body, "hello world") == 0);
	CHECK(answers[1].status == 200 && answers[1].error[0] == '\0');
	CHECK(strstr(answers[2].error, "only http://") != NULL);
	CHECK(!fs.nested && fs.depth == 0);

	/* The log: one line per request, the password redacted. */
	CHECK(strstr(log_text, "GET http://h/a -> 200, 11 bytes") != NULL);
	CHECK(strstr(log_text, "POST http://h/dorequest.php r=login2&u=Luiz&p=[redacted] -> 200") != NULL);
	CHECK(strstr(log_text, "hunter2") == NULL);
	/* The queue is closed now. */
	CHECK(!lw_http_queue_submit(&q, "http://h/", NULL, 0, NULL, on_done, NULL));
	CHECK(lw_http_queue_is_closed(&q) && lw_http_queue_room(&q) == 0);

	/* Full queue, and requests too long for a slot. */
	CHECK(lw_http_queue_init(&q, &sync, &config));
	CHECK(!lw_http_queue_is_closed(&q) && lw_http_queue_room(&q) == LW_HTTP_QUEUE_SLOTS);
	for (i = 0; i < LW_HTTP_QUEUE_SLOTS; i++)
		CHECK(lw_http_queue_submit(&q, "http://h/", NULL, 0, NULL, NULL, NULL));
	CHECK(lw_http_queue_room(&q) == 0);
	CHECK(!lw_http_queue_submit(&q, "http://h/", NULL, 0, NULL, NULL, NULL));
	memset(long_url, 'a', sizeof long_url);
	memcpy(long_url, "http://h/", 9);
	long_url[sizeof long_url - 1] = '\0';
	memset(long_body, 'b', sizeof long_body);

	/* Closing cancels what waits; the worker then runs nothing. */
	answer_count = 0;
	CHECK(lw_http_queue_init(&q, &sync, &config));
	CHECK(!lw_http_queue_submit(&q, long_url, NULL, 0, NULL, on_done, NULL));
	CHECK(!lw_http_queue_submit(&q, "http://h/", long_body, sizeof long_body, NULL, on_done, NULL));
	CHECK(lw_http_queue_submit(&q, "http://h/1", NULL, 0, NULL, on_done, (void *)0));
	CHECK(lw_http_queue_submit(&q, "http://h/2", NULL, 0, NULL, on_done, (void *)1));
	lw_http_queue_close(&q);
	fake_serve(&f, OK_11, strlen(OK_11));
	ops = fake_ops(&f);
	lw_http_queue_run(&q, &ops);
	CHECK(f.connects == 0);
	CHECK(lw_http_queue_poll(&q) == 2);
	CHECK(answer_count == 2 && answers[0].order == 0 && answers[1].order == 1);
	CHECK(strcmp(answers[0].error, "cancelled") == 0 && strcmp(answers[1].error, "cancelled") == 0);

	/* The User-Agent changes with the game's core (#115): a bad one is
	 * refused and changes nothing; a good one goes in the next request. */
	answer_count = 0;
	CHECK(lw_http_queue_init(&q, &sync, &config));
	CHECK(!lw_http_queue_set_user_agent(&q, NULL));
	CHECK(!lw_http_queue_set_user_agent(&q, ""));
	CHECK(!lw_http_queue_set_user_agent(&q, "UA\r\nX-Evil: 1"));
	memset(long_url, 'u', sizeof long_url);
	long_url[LW_HTTP_QUEUE_AGENT_MAX] = '\0'; /* one too many */
	CHECK(!lw_http_queue_set_user_agent(&q, long_url));
	CHECK(strcmp(q.user_agent, "LuWii/0 (test)") == 0);
	CHECK(lw_http_queue_set_user_agent(&q, "LuWii/0 (test) fceumm_libretro/SVN-fb919fb"));
	CHECK(lw_http_queue_submit(&q, "http://h/ua", NULL, 0, NULL, on_done, (void *)0));
	fake_serve(&f, OK_11, strlen(OK_11));
	ops = fake_ops(&f);
	lw_http_queue_run(&q, &ops);
	CHECK(strstr(f.sent, "User-Agent: LuWii/0 (test) fceumm_libretro/SVN-fb919fb\r\n") != NULL);
	CHECK(lw_http_queue_poll(&q) == 1 && answers[0].status == 200);

	lw_log_init(NULL, NULL, NULL);
}

/* A callback that polls again (as a shutdown path might) must not get the
 * same answer twice; Content-Type reaches the request. */
static struct lw_http_queue nested_q;
static int nested_calls[4];

static void on_done_nested(void *user, const struct lw_http_response *res)
{
	int i = (int)(size_t)user;

	(void)res;
	nested_calls[i]++;
	lw_http_queue_poll(&nested_q); /* delivers the others, never this one */
}

static void test_queue_nested(void)
{
	struct fake_sync fs;
	struct lw_http_sync sync = make_sync(&fs, &nested_q);
	struct lw_http_config config = { "LuWii/0 (test)", 0, 0, 0 };
	struct fake f;
	struct lw_net_ops ops;

	CHECK(lw_http_queue_init(&nested_q, &sync, &config));
	CHECK(lw_http_queue_submit(&nested_q, "http://h/0", NULL, 0, NULL, on_done_nested, (void *)0));
	CHECK(lw_http_queue_submit(&nested_q, "http://h/1", NULL, 0, NULL, on_done_nested, (void *)1));
	CHECK(lw_http_queue_submit(&nested_q, "http://h/2", "{}", 2, "application/json", on_done_nested,
	                           (void *)2));
	CHECK(!lw_http_queue_submit(&nested_q, "http://h/3", "x", 1, "text/plain\r\nX-Evil: 1",
	                            on_done_nested, (void *)3));

	fake_serve(&f, OK_11, strlen(OK_11));
	ops = fake_ops(&f);
	lw_http_queue_run(&nested_q, &ops);
	CHECK(strstr(f.sent, "Content-Type: application/json\r\nContent-Length: 2\r\n") != NULL);
	CHECK(lw_http_queue_poll(&nested_q) >= 1);
	CHECK(nested_calls[0] == 1 && nested_calls[1] == 1 && nested_calls[2] == 1 && nested_calls[3] == 0);
	CHECK(lw_http_queue_poll(&nested_q) == 0);
}

/* At debug level the worker logs, but only under a log lock. */
static void fake_log_lock(void *user)
{
	(void)user;
}

static void test_worker_debug(void)
{
	static struct lw_http_queue q;
	struct fake_sync fs;
	struct lw_http_sync sync = make_sync(&fs, &q);
	struct lw_http_config config = { "LuWii/0 (test)", 0, 0, 0 };
	struct fake f;
	struct lw_net_ops ops;
	int pass;

	for (pass = 0; pass < 2; pass++) {
		log_text[0] = '\0';
		lw_log_init(NULL, log_sink, NULL);
		CHECK(lw_log_set_levels("http=debug"));
		lw_log_set_lock(pass ? fake_log_lock : NULL, pass ? fake_log_lock : NULL, NULL);
		CHECK(lw_http_queue_init(&q, &sync, &config));
		CHECK(lw_http_queue_submit(&q, "http://h/x?u=Luiz&t=sekrit-token", NULL, 0, NULL, NULL, NULL));
		fake_serve(&f, OK_11, strlen(OK_11));
		ops = fake_ops(&f);
		lw_http_queue_run(&q, &ops);
		CHECK(lw_http_queue_poll(&q) == 1);
		if (pass)
			CHECK(strstr(log_text, "D GET http://h/x?u=Luiz&t=[redacted]: started (worker)") != NULL);
		else
			CHECK(strstr(log_text, "started (worker)") == NULL);
		CHECK(strstr(log_text, "sekrit") == NULL);
	}
	lw_log_set_lock(NULL, NULL, NULL);
	lw_log_init(NULL, NULL, NULL);
}

int main(void)
{
	test_get();
	test_big_chunked();
	test_post();
	test_timeouts();
	test_prepare();
	test_failures();
	test_queue();
	test_queue_nested();
	test_worker_debug();
	if (failures) {
		fprintf(stderr, "test_http_client: %d check(s) failed\n", failures);
		return 1;
	}
	printf("test_http_client: all checks passed\n");
	return 0;
}
