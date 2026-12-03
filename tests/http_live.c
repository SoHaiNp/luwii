/* Live test of the HTTP client on Linux: real sockets, the worker thread and
 * the queue, against the local server that tests/http_live.py starts. Not a
 * unit test: run through that script (`make test`).
 *
 *   test_http_live <out-dir> <request>...
 *
 * request is "GET:<url>", "POST:<url>" (a login-like body with fake
 * secrets) or "HOLD:<url>" (a GET that is not waited for: the program stops
 * the queue while it runs, which must cancel it). Each answer's body goes to
 * <out-dir>/<n>.body; stdout gets one line per request:
 *
 *   <n> <status> <body bytes> <error, or "ok">
 *
 * The log (stderr) is the hub's own, with credentials redacted.
 */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "core/log.h"
#include "platform/common/http_posix.h"

#define MAX_REQUESTS 64
#define DEADLINE_MS 30000

static const char POST_BODY[] = "r=login2&u=tester&p=fake-password-123&t=fake-token-456";

struct result {
	int done;
	int status;
	size_t len;
	char error[96];
};

static struct result results[MAX_REQUESTS];
static const char *out_dir;
static int completed;

static uint32_t now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint32_t)((uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u);
}

static void sleep_ms(unsigned ms)
{
	struct timespec ts;

	ts.tv_sec = 0;
	ts.tv_nsec = (long)ms * 1000000L;
	nanosleep(&ts, NULL);
}

static void log_to_stderr(void *user, const char *line)
{
	(void)user;
	fprintf(stderr, "%s\n", line);
}

static void on_done(void *user, const struct lw_http_response *res)
{
	size_t i = (size_t)user;
	struct result *r = &results[i];
	char path[1024];
	FILE *f;

	r->done = 1;
	r->status = res->status;
	r->len = res->body_len;
	snprintf(r->error, sizeof r->error, "%s", res->error ? res->error : "ok");
	completed++;
	if (!res->body)
		return;
	snprintf(path, sizeof path, "%s/%lu.body", out_dir, (unsigned long)i);
	f = fopen(path, "wb");
	if (!f || fwrite(res->body, 1, res->body_len, f) != res->body_len)
		fprintf(stderr, "could not write %s\n", path);
	if (f)
		fclose(f);
}

int main(int argc, char **argv)
{
	static struct lw_http_posix http;
	struct lw_http_config config = { "LuWii/test (Linux) http-live/1", 3000, 10000, 1024 * 1024 };
	int count = argc - 2, next = 0, submitted = 0, held = 0, i;
	uint32_t start;

	if (argc < 3 || count > MAX_REQUESTS) {
		fprintf(stderr, "usage: %s <out-dir> GET:<url>|POST:<url>|HOLD:<url>... (at most %d)\n",
		        argv[0], MAX_REQUESTS);
		return 2;
	}
	out_dir = argv[1];
	lw_log_init(now_ms, log_to_stderr, NULL);
	if (!lw_log_set_levels(getenv("LUWII_LOG"))) {
		fprintf(stderr, "bad LUWII_LOG\n");
		return 2;
	}
	if (!lw_http_posix_start(&http, &config))
		return 1;

	start = now_ms();
	/* Keep the queue fed (it has LW_HTTP_QUEUE_SLOTS slots) and poll it, as
	 * the hub's main loop would, until every awaited request is answered. */
	while ((next < count || completed < count - held) &&
	       (uint32_t)(now_ms() - start) < DEADLINE_MS) {
		while (next < count && submitted - completed < LW_HTTP_QUEUE_SLOTS) {
			const char *arg = argv[2 + next];
			const char *colon = strchr(arg, ':');
			int post = strncmp(arg, "POST:", 5) == 0;

			if (strncmp(arg, "HOLD:", 5) == 0)
				held++;
			if (!colon || (!post && strncmp(arg, "GET:", 4) != 0 && strncmp(arg, "HOLD:", 5) != 0)) {
				fprintf(stderr, "bad request argument: %s\n", arg);
				return 2;
			}
			if (!lw_http_queue_submit(&http.queue, colon + 1, post ? POST_BODY : NULL,
			                          post ? strlen(POST_BODY) : 0, NULL, on_done,
			                          (void *)(size_t)next)) {
				snprintf(results[next].error, sizeof results[next].error, "not submitted");
				results[next].done = 1;
				completed++;
			}
			submitted++;
			next++;
		}
		lw_http_queue_poll(&http.queue);
		sleep_ms(5);
	}
	/* Give the worker time to start the held request, so stopping cancels a
	 * transfer in progress, not just a waiting one. Then stop: it cancels the
	 * held requests (and anything left after the deadline). */
	sleep_ms(300);
	lw_http_posix_stop(&http);

	for (i = 0; i < count; i++)
		printf("%d %d %lu %s\n", i, results[i].status, (unsigned long)results[i].len,
		       results[i].done ? results[i].error : "never-answered");
	return 0;
}
