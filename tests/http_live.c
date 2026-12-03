/* Live test of the HTTP client: real sockets, the worker thread and the
 * queue, against the local server that tests/http_live.py starts. Not a
 * unit test: run through that script (`make test` on Linux, `make
 * test-dolphin` for the Wii).
 *
 * Linux:  test_http_live <out-dir> <request>...
 *         answers on stdout, the log on stderr.
 * Wii:    test_http_live.dol reads its requests from sd:/luwii-http/
 *         requests.txt (one per line) and writes everything to
 *         sd:/luwii-http/: results.txt, client.log, <n>.body and
 *         status.txt (the exit status, written last).
 *
 * request is "GET:<url>", "POST:<url>" (a login-like body with fake
 * secrets) or "HOLD:<url>" (a GET that is not waited for: the program stops
 * the queue while it runs, which must cancel it). Each answer's body goes to
 * <out-dir>/<n>.body; the results get one line per request:
 *
 *   <n> <status> <body bytes> <error, or "ok">
 *
 * The log is the hub's own (at debug level on the Wii; LUWII_LOG on Linux),
 * with credentials redacted.
 */
#ifdef __wii__
#define _DEFAULT_SOURCE /* newlib: usleep */
#else
#define _POSIX_C_SOURCE 200809L
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/log.h"

#ifdef __wii__
#include <fat.h>
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <unistd.h>

#include "platform/wii/net.h"
#define AGENT "LuWii/test (Wii) http-live/1"
#define WII_DIR "sd:/luwii-http"
#else
#include <time.h>

#include "platform/common/http_posix.h"
#define AGENT "LuWii/test (Linux) http-live/1"
#endif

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

#ifdef __wii__
static struct lw_http_wii http;
static FILE *log_file;
static u64 t0;

static uint32_t now_ms(void)
{
	return (uint32_t)ticks_to_millisecs(gettime() - t0);
}

static void sleep_ms(unsigned ms)
{
	usleep(ms * 1000u);
}

static void log_line(void *user, const char *line)
{
	(void)user;
	SYS_Report("%s\n", line);
	if (log_file) {
		fprintf(log_file, "%s\n", line);
		fflush(log_file);
	}
}

static bool http_start(const struct lw_http_config *config)
{
	return lw_http_wii_start(&http, config);
}

static void http_stop(void)
{
	/* Generous: the test measures the stop itself (under a second). */
	if (!lw_http_wii_stop(&http, 10000))
		LW_LOGE("test", "the network worker did not stop");
}

static struct lw_http_queue *queue(void)
{
	return &http.queue;
}
#else
static struct lw_http_posix http;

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

static void log_line(void *user, const char *line)
{
	(void)user;
	fprintf(stderr, "%s\n", line);
}

static bool http_start(const struct lw_http_config *config)
{
	return lw_http_posix_start(&http, config);
}

static void http_stop(void)
{
	lw_http_posix_stop(&http);
}

static struct lw_http_queue *queue(void)
{
	return &http.queue;
}
#endif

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
		LW_LOGE("test", "could not write %s", path);
	if (f)
		fclose(f);
}

/* Runs the requests; the results go to out. 0, or 2 for a bad argument. */
static int run(int count, char **requests, FILE *out)
{
	struct lw_http_config config = { AGENT, 3000, 10000, 1024 * 1024 };
	int next = 0, submitted = 0, held = 0, i;
	uint32_t start;

	if (!http_start(&config))
		return 1;
	start = now_ms();
	/* Keep the queue fed (it has LW_HTTP_QUEUE_SLOTS slots) and poll it, as
	 * the hub's main loop would, until every awaited request is answered. */
	while ((next < count || completed < count - held) &&
	       (uint32_t)(now_ms() - start) < DEADLINE_MS) {
		while (next < count && submitted - completed < LW_HTTP_QUEUE_SLOTS) {
			const char *arg = requests[next];
			const char *colon = strchr(arg, ':');
			int post = strncmp(arg, "POST:", 5) == 0;

			if (strncmp(arg, "HOLD:", 5) == 0)
				held++;
			if (!colon || (!post && strncmp(arg, "GET:", 4) != 0 && strncmp(arg, "HOLD:", 5) != 0)) {
				LW_LOGE("test", "bad request argument: %s", arg);
				http_stop();
				return 2;
			}
			if (!lw_http_queue_submit(queue(), colon + 1, post ? POST_BODY : NULL,
			                          post ? strlen(POST_BODY) : 0, NULL, on_done,
			                          (void *)(size_t)next)) {
				snprintf(results[next].error, sizeof results[next].error, "not submitted");
				results[next].done = 1;
				completed++;
			}
			submitted++;
			next++;
		}
		lw_http_queue_poll(queue());
		sleep_ms(5);
	}
	/* Give the worker time to start the held request, so stopping cancels a
	 * transfer in progress, not just a waiting one. Then stop: it cancels the
	 * held requests (and anything left after the deadline). */
	sleep_ms(300);
	start = now_ms();
	http_stop();
	LW_LOGI("test", "stopped in %lu ms", (unsigned long)(now_ms() - start));

	for (i = 0; i < count; i++)
		fprintf(out, "%d %d %lu %s\n", i, results[i].status, (unsigned long)results[i].len,
		        results[i].done ? results[i].error : "never-answered");
	return 0;
}

#ifdef __wii__
/* Shows the progress on the TV too, for runs on a real console. */
static void console_on(void)
{
	GXRModeObj *mode;
	void *fb;

	VIDEO_Init();
	mode = VIDEO_GetPreferredMode(NULL);
	fb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
	console_init(fb, 20, 20, mode->fbWidth, mode->xfbHeight, mode->fbWidth * VI_DISPLAY_PIX_SZ);
	VIDEO_Configure(mode);
	VIDEO_SetNextFramebuffer(fb);
	VIDEO_SetBlack(false);
	VIDEO_Flush();
	VIDEO_WaitVSync();
}

int main(void)
{
	static char text[16384];
	static char *requests[MAX_REQUESTS];
	int count = 0, status;
	size_t n;
	char *line;
	FILE *f;

	t0 = gettime();
	console_on();
	printf("LuWii HTTP live test\n");
	if (!fatInitDefault()) {
		printf("no SD card\n");
		return 1;
	}
	out_dir = WII_DIR;
	log_file = fopen(WII_DIR "/client.log", "w");
	lw_log_init(now_ms, log_line, NULL);
	lw_log_set_levels("debug");
	f = fopen(WII_DIR "/requests.txt", "r");
	if (!f) {
		LW_LOGE("test", "no %s/requests.txt", WII_DIR);
		return 2;
	}
	n = fread(text, 1, sizeof text - 1, f);
	fclose(f);
	text[n] = '\0';
	for (line = strtok(text, "\r\n"); line && count < MAX_REQUESTS; line = strtok(NULL, "\r\n"))
		if (*line)
			requests[count++] = line;
	printf("%d requests\n", count);
	f = fopen(WII_DIR "/results.tmp", "w");
	if (!f) {
		LW_LOGE("test", "cannot write the results");
		return 1;
	}
	status = run(count, requests, f);
	fclose(f);
	/* Renamed when complete: a results.txt is never half written. */
	rename(WII_DIR "/results.tmp", WII_DIR "/results.txt");
	if (log_file)
		fclose(log_file);
	/* Dolphin's exit code is not the program's: write it for the script. */
	f = fopen(WII_DIR "/status.txt", "w");
	if (f) {
		fprintf(f, "%d\n", status);
		fclose(f);
	}
	printf("done (%d)\n", status);
	return status;
}
#else
static uint32_t log_clock(void)
{
	return now_ms();
}

int main(int argc, char **argv)
{
	if (argc < 3 || argc - 2 > MAX_REQUESTS) {
		fprintf(stderr, "usage: %s <out-dir> GET:<url>|POST:<url>|HOLD:<url>... (at most %d)\n",
		        argv[0], MAX_REQUESTS);
		return 2;
	}
	out_dir = argv[1];
	lw_log_init(log_clock, log_line, NULL);
	if (!lw_log_set_levels(getenv("LUWII_LOG"))) {
		fprintf(stderr, "bad LUWII_LOG\n");
		return 2;
	}
	return run(argc - 2, argv + 2, stdout);
}
#endif
