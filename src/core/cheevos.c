#include "core/cheevos.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/cheevos_account.h"
#include "core/frontend.h"
#include "core/http.h"
#include "core/log.h"
#include "core/version.h"
#include "rc_client.h"
#include "rc_consoles.h"
#include "rc_libretro.h"

#define MOD "ra"
/* Requests rc_client asked for that have not been answered yet. More than
 * the queue's slots: unlocks earned in the same frame wait their turn. */
#define CALLS 64

enum { CALL_FREE, CALL_WAITING, CALL_SENT, CALL_FAILED };
/* The loader thread: none; building a set; done, waiting to be joined. */
enum { LOADER_IDLE, LOADER_RUNNING, LOADER_DONE };
/* How a request for a game's achievement set begins (rc_api puts r first). */
#define SET_REQUEST "r=achievementsets&"
#define AWARD_REQUEST "r=awardachievement&"
#define LOGIN_REQUEST "r=login2&"
/* Smaller answers are built on the main thread: in well under a ms, and
 * among them every "unknown game" answer (rc_client then makes it the
 * current game without its lock: it must not happen on the loader). */
#define LOADER_MIN_BYTES 4096
/* Retries after no answer (#92). A token login is tried again for the
 * whole session, 60 s after the failure, the pause doubling up to 5 min:
 * at least the Wii's pause before it brings a failed network up again
 * (platform/wii/net.c), so each retry finds that pause over and brings it
 * up. A game's set is tried LOAD_RETRIES more times, 15 s, 30 s, 60 s
 * after the failure. */
#define LOGIN_RETRY_MS 60000u
#define LOGIN_RETRY_MAX_MS 300000u
#define LOAD_RETRY_MS 15000u
#define LOAD_RETRIES 3

/* One request rc_client asked for. */
struct call {
	int state;
	uint32_t seq;  /* order of the waiting ones */
	rc_client_server_callback_t callback;
	void *callback_data;
	/* CALL_WAITING: the request, copied (rc_client frees its own as soon
	 * as server_call returns): url, then post data, then content type,
	 * each NUL-terminated. */
	char *copy;
	size_t copy_len; /* wiped before it is freed: it holds the token, or a password */
	bool has_post, has_type;
	bool set; /* asks for a game's achievement set */
	bool award; /* an unlock: see without_remaining */
	bool login; /* a login: a 5xx answer counts as none (#92) */
};

static struct {
	rc_client_t *client;
	struct lw_cheevos_hooks hooks;
	struct lw_http_queue *http;
	enum lw_cheevos_state state;
	enum lw_cheevos_state login; /* LOGGED_OUT, LOGGING_IN, LOGGED_IN or FAILED: the state without a game */
	enum lw_cheevos_login_error login_error;
	bool password_login;
	bool disabled; /* lw_cheevos_set_enabled(false) */
	/* The game lw_cheevos_load_game was given (until lw_cheevos_unload_game),
	 * and whether rc_client was asked to load it. */
	bool wanted, load_started;
	char game_path[512];
	const void *game_data;
	size_t game_size;
	bool memory_ready;
	uint32_t memory_console; /* the system the map was built for; 0: none */
	bool offline; /* an unlock failed and waits for a retry */
	rc_libretro_memory_regions_t memory;
	struct call calls[CALLS];
	uint32_t next_seq;
	bool closing; /* in deinit: answers are made up, not the server's */
	bool cancelled_load; /* lw_cheevos_unload_game cancelled a load under way */
	char log_level; /* the letter rc_client's messages are logged with */
	/* The loader thread (#87). With it, calls[], loader and the load's
	 * result below are shared with it: touched only under lock(). */
	struct lw_cheevos_threads threads;
	bool has_threads;
	int loader;
	struct {
		rc_client_server_callback_t callback;
		void *data;
		char *body; /* the answer, copied (NUL-terminated) */
		size_t len;
		int status;
	} job;
	/* The load's result, reported by lw_cheevos_poll on the main thread. */
	bool load_pending;
	int load_result;
	char load_error[160];
	/* Retries after no answer (#92), main thread only. The stored login
	 * is kept (and wiped once not needed) to try it again; a password
	 * never is. */
	bool login_retry;  /* a token login got no answer: tried again at login_retry_at */
	unsigned login_retries;
	uint32_t login_retry_at;
	char retry_user[LW_CHEEVOS_USER_MAX];
	char retry_token[LW_CHEEVOS_TOKEN_MAX];
	bool retries_held; /* lw_cheevos_hold_retries: the keyboard is open */
	bool load_retry; /* the game's set got no answer: loaded again at load_retry_at */
	unsigned load_retries;
	uint32_t load_retry_at;
} ra;

/* Outside ra: set from the command line, before lw_cheevos_init. */
static unsigned test_slow_set_ms;
static unsigned test_retry_ms;

/* The pause before retry number n + 1 (n from 0): first, doubled each
 * time, at most max; first replaced by --test-retry-ms. */
static uint32_t retry_pause(uint32_t first, unsigned n, uint32_t max)
{
	uint32_t pause = test_retry_ms ? test_retry_ms : first;

	if (test_retry_ms && max < test_retry_ms)
		max = test_retry_ms;
	while (n-- && pause < max)
		pause *= 2;
	return pause < max ? pause : max;
}

/* "300 ms", "4 s": a pause for the log. */
static const char *pause_text(char *buf, size_t cap, uint32_t ms)
{
	if (ms < 1000)
		snprintf(buf, cap, "%lu ms", (unsigned long)ms);
	else
		snprintf(buf, cap, "%lu s", (unsigned long)(ms + 999) / 1000);
	return buf;
}

/* The queue is closing (the exit): an answer that is "cancelled" is not
 * the server's, and nothing is tried again. */
static bool exiting(void)
{
	return !ra.http || lw_http_queue_is_closed(ra.http);
}

/* No more login retries: the stored token's copy wiped. */
static void stop_login_retry(void)
{
	ra.login_retry = false;
	ra.login_retries = 0;
	lw_cheevos_wipe(ra.retry_token, sizeof ra.retry_token);
	ra.retry_user[0] = '\0';
}

static void lock(void)
{
	if (ra.has_threads)
		ra.threads.lock(ra.threads.user);
}

static void unlock(void)
{
	if (ra.has_threads)
		ra.threads.unlock(ra.threads.user);
}

static void send_note(const struct lw_cheevos_message *msg)
{
	lw_log(MOD, msg->kind == LW_CHEEVOS_NOTE_PROBLEM ? 'W' : 'I', "%s", msg->text);
	if (ra.hooks.note)
		ra.hooks.note(ra.hooks.user, msg);
}

/* screen: the short form for the popup (NULL: the text itself). */
static void note(enum lw_cheevos_note kind, const char *screen, const char *fmt, ...)
    LW_PRINTF(3, 4);

static void note(enum lw_cheevos_note kind, const char *screen, const char *fmt, ...)
{
	struct lw_cheevos_message msg;
	char text[256];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(text, sizeof text, fmt, ap);
	va_end(ap);
	memset(&msg, 0, sizeof msg);
	msg.kind = kind;
	msg.text = text;
	msg.screen = screen;
	send_note(&msg);
}

/* ---- rc_client callbacks ---------------------------------------------- */

/* rc_client's own log, redacted all the same (it never prints the token
 * today; this keeps it so). */
static void RC_CCONV client_log(const char *message, const rc_client_t *client)
{
	char clean[512], aborted[32];
	bool ours;

	(void)client;
	lw_http_redact(clean, sizeof clean, message, strlen(message));
	/* While closing, its complaints are about the answers made up in
	 * deinit (a ping "not sent"): debug only, not a warning on every exit.
	 * The same for a game's load that lw_cheevos_unload_game cancelled
	 * (rc_client reports it when the load's next answer comes): logged
	 * there already. */
	snprintf(aborted, sizeof aborted, "Load failed (%d)", RC_ABORTED);
	ours = ra.cancelled_load && strncmp(clean, aborted, strlen(aborted)) == 0;
	if (ours)
		ra.cancelled_load = false;
	lw_log(MOD, ra.closing || ours ? 'D' : ra.log_level, "rc_client: %s", clean);
}

static void RC_CCONV core_memory_info(uint32_t id, rc_libretro_core_memory_info_t *info)
{
	size_t size = 0;

	info->data = lw_frontend_memory(id, &size);
	info->size = size;
}

/* The map from the system's addresses to the core's memory, built on the
 * first read: rc_client knows the system (from the server's answer) before
 * it checks the achievements' addresses, and asks for memory only then. */
static bool memory_for(const rc_client_t *client)
{
	const rc_client_game_t *game = rc_client_get_game_info(client);
	uint32_t console = game ? game->console_id : 0;

	if (console == ra.memory_console)
		return ra.memory_ready;
	ra.memory_console = console;
	ra.memory_ready = console && rc_libretro_memory_init(&ra.memory, lw_frontend_memory_map(),
	                                                     core_memory_info, console) != 0;
	if (!console)
		return false;
	if (ra.memory_ready)
		LW_LOGD(MOD, "memory for system %u: %u bytes in %u regions", (unsigned)console,
		        (unsigned)ra.memory.total_size, (unsigned)ra.memory.count);
	else
		LW_LOGW(MOD, "the core exposes no memory for system %u: no achievement can trigger",
		        (unsigned)console);
	return ra.memory_ready;
}

static uint32_t RC_CCONV read_memory(uint32_t address, uint8_t *buffer, uint32_t num_bytes,
                                     rc_client_t *client)
{
	if (!memory_for(client))
		return 0;
	return rc_libretro_memory_read(&ra.memory, address, buffer, num_bytes);
}

/* A request's copy, wiped, then freed. */
static void free_copy(char *copy, size_t len)
{
	if (copy)
		lw_http_wipe(copy, len);
	free(copy);
}

static void free_call(struct call *c)
{
	free_copy(c->copy, c->copy_len);
	c->copy = NULL;
	c->state = CALL_FREE;
}

/* ---- the loader thread ------------------------------------------------ */

/* On the loader thread: builds the set (rc_client's callback for the
 * answer). What it asks for meanwhile waits in calls[] (server_call) and
 * its result in load_pending (load_done), for lw_cheevos_poll. */
static void loader_main(void *arg)
{
	rc_api_server_response_t response;
	uint32_t start = lw_log_now_ms();

	(void)arg;
	/* Tests: a bigger set's work, as a busy wait. */
	while (test_slow_set_ms && lw_log_now_ms() - start < test_slow_set_ms)
		;
	start = lw_log_now_ms();
	memset(&response, 0, sizeof response);
	response.body = ra.job.body;
	response.body_length = ra.job.len;
	response.http_status_code = ra.job.status;
	ra.job.callback(&response, ra.job.data);
	free(ra.job.body);
	ra.job.body = NULL;
	/* The time it took while the game ran: the loader only gets the CPU
	 * when the game's thread and the card writers leave it idle. */
	LW_LOGI(MOD, "achievement set prepared in %lu ms on the loader thread (%lu KB)",
	        (unsigned long)(lw_log_now_ms() - start), (unsigned long)(ra.job.len / 1024));
	lock();
	ra.loader = LOADER_DONE;
	unlock();
}

/* Main thread: hands a set's answer to the loader thread. false: build it
 * here instead (no threads, no log lock, closing, or no memory). */
static bool hand_to_loader(rc_client_server_callback_t callback, void *data,
                           const struct lw_http_response *res)
{
	char *body;
	bool idle;

	if (!ra.has_threads || !lw_log_has_lock() || ra.closing)
		return false;
	lock();
	idle = ra.loader == LOADER_IDLE; /* one set at a time */
	unlock();
	if (!idle)
		return false;
	body = malloc(res->body_len + 1);
	if (!body)
		return false;
	memcpy(body, res->body, res->body_len);
	body[res->body_len] = '\0';
	ra.job.callback = callback;
	ra.job.data = data;
	ra.job.body = body;
	ra.job.len = res->body_len;
	ra.job.status = res->status;
	lock();
	ra.loader = LOADER_RUNNING;
	unlock();
	if (!ra.threads.start(ra.threads.user, loader_main, NULL)) {
		lock();
		ra.loader = LOADER_IDLE;
		unlock();
		free(body);
		ra.job.body = NULL;
		LW_LOGW(MOD, "no loader thread: the achievement set is built on the game's thread");
		return false;
	}
	LW_LOGD(MOD, "achievement set (%lu bytes) handed to the loader thread",
	        (unsigned long)res->body_len);
	return true;
}

/* Main thread: the loader finished: joined, so another can start. */
static void reap_loader(void)
{
	bool done;

	lock();
	done = ra.loader == LOADER_DONE;
	unlock();
	if (!done)
		return;
	ra.threads.join(ra.threads.user);
	lock();
	ra.loader = LOADER_IDLE;
	unlock();
}

/* ---- requests ----------------------------------------------------------- */

/* An unlock's answer that comes while no game is loaded (after
 * lw_cheevos_unload_game: Quit game, or the exit): rc_client's handler of
 * a successful unlock that completes the game ("AchievementsRemaining":
 * 0) reads the current game without checking it is there (rcheevos v12.4
 * and v12.5). The field is renamed in a copy of the answer (same length),
 * so rc_client takes the count as unknown; the rest is the server's. NULL:
 * nothing to change, or no memory (the answer goes as it is). */
static char *without_remaining(const struct lw_http_response *res)
{
	static const char key[] = "\"AchievementsRemaining\"";
	const size_t n = sizeof key - 1;
	char *copy;
	size_t at;
	bool found = false;

	if (res->error || res->body_len < n)
		return NULL;
	copy = malloc(res->body_len + 1);
	if (!copy)
		return NULL;
	memcpy(copy, res->body, res->body_len);
	copy[res->body_len] = '\0';
	for (at = 0; at + n <= res->body_len; at++)
		if (memcmp(copy + at, key, n) == 0) {
			copy[at + n - 2] = '_'; /* "AchievementsRemainin_" */
			found = true;
		}
	if (!found) {
		free(copy);
		return NULL;
	}
	LW_LOGD(MOD, "an unlock answered with no game loaded: its count of what is left dropped");
	return copy;
}

static void on_http_done(void *user, const struct lw_http_response *res)
{
	struct call *c = user;
	rc_api_server_response_t response;
	rc_client_server_callback_t callback;
	void *data;
	bool set, no_answer;
	uint32_t start;
	char *edited = NULL, server_failed[40];

	if (c->award && !rc_client_get_game_info(ra.client))
		edited = without_remaining(res);
	/* Free the record first: the callback may ask for another request. */
	lock();
	callback = c->callback;
	data = c->callback_data;
	set = c->set && !res->error && res->status == 200;
	/* A login's or a set's answer from a failing server (5xx, often an
	 * HTML page from a proxy: rc_client would take it as a refusal) is no
	 * answer: tried again (#92). A 4xx or a JSON refusal stays one. */
	no_answer = res->error || ((c->login || c->set) && res->status >= 500);
	free_call(c);
	unlock();
	/* A game's set, big enough to be worth a thread (LOADER_MIN_BYTES). */
	if (set && res->body_len >= LOADER_MIN_BYTES && hand_to_loader(callback, data, res))
		return;
	memset(&response, 0, sizeof response);
	if (no_answer) {
		/* Never reached the server, or the answer was cut: rc_client
		 * retries these (an unlock is kept until it gets through). */
		if (!res->error)
			snprintf(server_failed, sizeof server_failed, "server error %d", res->status);
		response.body = res->error ? res->error : server_failed;
		response.body_length = strlen(response.body);
		response.http_status_code = RC_API_SERVER_RESPONSE_RETRYABLE_CLIENT_ERROR;
	} else {
		response.body = edited ? edited : res->body;
		response.body_length = res->body_len;
		response.http_status_code = res->status;
	}
	start = lw_log_now_ms();
	callback(&response, data);
	free(edited);
	if (set)
		LW_LOGI(MOD, "achievement set prepared in %lu ms on the game's thread (%lu KB)",
		        (unsigned long)(lw_log_now_ms() - start), (unsigned long)(res->body_len / 1024));
}

/* Main thread. */
static void submit(struct call *c, const char *url, const char *post, const char *type)
{
	bool ok = lw_http_queue_submit(ra.http, url, post, post ? strlen(post) : 0, type,
	                               on_http_done, c);

	lock();
	/* Refused (too long, say): reported by the next poll. */
	c->state = ok ? CALL_SENT : CALL_FAILED;
	unlock();
}

/* Copies the request to send it when the queue has room. Under lock(). */
static bool keep_for_later(struct call *c, const rc_api_request_t *request)
{
	size_t lu = strlen(request->url) + 1;
	size_t lp = request->post_data ? strlen(request->post_data) + 1 : 0;
	size_t lt = request->content_type ? strlen(request->content_type) + 1 : 0;

	c->copy = malloc(lu + lp + lt);
	if (!c->copy)
		return false;
	c->copy_len = lu + lp + lt;
	memcpy(c->copy, request->url, lu);
	if (lp)
		memcpy(c->copy + lu, request->post_data, lp);
	if (lt)
		memcpy(c->copy + lu + lp, request->content_type, lt);
	c->has_post = lp != 0;
	c->has_type = lt != 0;
	c->seq = ra.next_seq++;
	c->state = CALL_WAITING;
	return true;
}

/* From the main thread, or from the loader thread while it builds a set
 * (the session request): then the HTTP queue, which is the main thread's,
 * is left alone and the request waits for lw_cheevos_poll. */
static void RC_CCONV server_call(const rc_api_request_t *request,
                                 rc_client_server_callback_t callback, void *callback_data,
                                 rc_client_t *client)
{
	struct call *c = NULL;
	bool now = false;
	size_t i;

	(void)client;
	lock();
	for (i = 0; i < CALLS; i++) {
		if (ra.calls[i].state == CALL_FREE) {
			c = &ra.calls[i];
			break;
		}
	}
	if (c) {
		c->callback = callback;
		c->callback_data = callback_data;
		c->copy = NULL;
		c->set = request->post_data &&
		         strncmp(request->post_data, SET_REQUEST, sizeof SET_REQUEST - 1) == 0;
		c->login = request->post_data &&
		           strncmp(request->post_data, LOGIN_REQUEST, sizeof LOGIN_REQUEST - 1) == 0;
		c->award = request->post_data &&
		           strncmp(request->post_data, AWARD_REQUEST, sizeof AWARD_REQUEST - 1) == 0;
		/* Failed unless sent or kept below: reported by the next poll. */
		c->state = CALL_FAILED;
		if (ra.http && ra.loader == LOADER_IDLE) {
			/* With no loader running, this is the main thread. */
			if (lw_http_queue_room(ra.http) > 0)
				now = true;
			else if (!lw_http_queue_is_closed(ra.http))
				(void)keep_for_later(c, request);
		} else if (ra.http) {
			(void)keep_for_later(c, request); /* sent by lw_cheevos_poll */
		}
	}
	unlock();
	if (now) {
		submit(c, request->url, request->post_data, request->content_type);
	} else if (!c) {
		/* CALLS requests unanswered at once: report this one right away
		 * (rc_client retries it) rather than lose its callback. */
		rc_api_server_response_t response;

		LW_LOGE(MOD, "more than %d requests waiting", CALLS);
		memset(&response, 0, sizeof response);
		response.body = "too many requests";
		response.body_length = strlen(response.body);
		response.http_status_code = RC_API_SERVER_RESPONSE_RETRYABLE_CLIENT_ERROR;
		callback(&response, callback_data);
	}
}

static void RC_CCONV event_handler(const rc_client_event_t *event, rc_client_t *client)
{
	(void)client;
	switch (event->type) {
	case RC_CLIENT_EVENT_ACHIEVEMENT_TRIGGERED: {
		struct lw_cheevos_message msg;
		char text[256];

		snprintf(text, sizeof text, "Unlocked: %s (%u points)", event->achievement->title,
		         (unsigned)event->achievement->points);
		memset(&msg, 0, sizeof msg);
		msg.kind = LW_CHEEVOS_NOTE_UNLOCK;
		msg.text = text;
		msg.title = event->achievement->title;
		msg.points = (unsigned)event->achievement->points;
		send_note(&msg);
		break;
	}
	case RC_CLIENT_EVENT_GAME_COMPLETED:
		note(LW_CHEEVOS_NOTE_INFO, "Every achievement unlocked!",
		     "Every achievement of this game unlocked");
		break;
	case RC_CLIENT_EVENT_SERVER_ERROR:
		if (ra.closing)
			LW_LOGW(MOD, "%s %u not sent before closing (an unlock can be earned again)",
			        event->server_error->api, (unsigned)event->server_error->related_id);
		else
			LW_LOGW(MOD, "server error (%s): %s", event->server_error->api,
			        event->server_error->error_message);
		break;
	case RC_CLIENT_EVENT_DISCONNECTED:
		ra.offline = true;
		note(LW_CHEEVOS_NOTE_PROBLEM, "Offline: achievements sent later",
		     "Offline: achievements will be sent when the connection is back");
		break;
	case RC_CLIENT_EVENT_RECONNECTED:
		ra.offline = false;
		note(LW_CHEEVOS_NOTE_INFO, "Back online: achievements sent",
		     "Back online: pending achievements sent");
		break;
	case RC_CLIENT_EVENT_ACHIEVEMENT_CHALLENGE_INDICATOR_SHOW:
		/* A challenge that can still be lost (e.g. "no damage") is under way. */
		LW_LOGD(MOD, "challenge started: %s", event->achievement->title);
		break;
	case RC_CLIENT_EVENT_ACHIEVEMENT_CHALLENGE_INDICATOR_HIDE:
		LW_LOGD(MOD, "challenge over: %s", event->achievement->title);
		break;
	case RC_CLIENT_EVENT_ACHIEVEMENT_PROGRESS_INDICATOR_SHOW:
	case RC_CLIENT_EVENT_ACHIEVEMENT_PROGRESS_INDICATOR_UPDATE:
		LW_LOGD(MOD, "progress: %s %s", event->achievement->title,
		        event->achievement->measured_progress);
		break;
	default:
		LW_LOGD(MOD, "event %u (not shown yet)", (unsigned)event->type);
		break;
	}
}

static void start_load(void);

static void RC_CCONV login_done(int result, const char *error, rc_client_t *client, void *userdata)
{
	const rc_client_user_t *user = rc_client_get_user_info(client);
	/* A password login's outcome is shown by who asked for it (the Wii's
	 * keyboard, the PC's --ra-login): logged only, no popup. */
	bool by_password = ra.password_login;
	char screen[64];

	(void)userdata;
	if (result == RC_ABORTED) { /* lw_cheevos_logout during the login */
		LW_LOGD(MOD, "login aborted");
		return;
	}
	if (result != RC_OK || !user) {
		ra.state = ra.login = LW_CHEEVOS_FAILED;
		ra.login_error = result == RC_INVALID_CREDENTIALS || result == RC_EXPIRED_TOKEN ||
		                         result == RC_ACCESS_DENIED
		                         ? LW_CHEEVOS_LOGIN_CREDENTIALS
		                         : result == RC_NO_RESPONSE ? LW_CHEEVOS_LOGIN_NO_ANSWER
		                                                    : LW_CHEEVOS_LOGIN_OTHER;
		ra.password_login = false;
		/* No answer, with the stored token (#92): tried again later, for
		 * the whole session. A refused token is not (#80's "log in
		 * again"), nor a password, which is not kept: who typed it sees
		 * the error and can send it again. */
		if (!by_password && ra.login_error == LW_CHEEVOS_LOGIN_NO_ANSWER && ra.retry_user[0] &&
		    exiting()) {
			LW_LOGI(MOD, "the login was cancelled by the exit: no retry");
			stop_login_retry();
			return;
		}
		if (!by_password && ra.login_error == LW_CHEEVOS_LOGIN_NO_ANSWER && ra.retry_user[0]) {
			uint32_t pause = retry_pause(LOGIN_RETRY_MS, ra.login_retries, LOGIN_RETRY_MAX_MS);
			char in[24];

			ra.login_retry = true;
			ra.login_retry_at = lw_log_now_ms() + pause;
			pause_text(in, sizeof in, pause);
			if (ra.login_retries)
				LW_LOGI(MOD, "login retry %u got no answer (%s): trying again in %s",
				        ra.login_retries, error ? error : rc_error_str(result), in);
			else
				note(LW_CHEEVOS_NOTE_PROBLEM, "Login failed: trying again",
				     "RetroAchievements login failed: %s: trying again in %s",
				     error ? error : rc_error_str(result), in);
			return;
		}
		if (ra.login_retries)
			LW_LOGI(MOD, "login retry %u failed: no more retries", ra.login_retries);
		stop_login_retry();
		if (by_password)
			LW_LOGW(MOD, "RetroAchievements login failed: %s",
			        error ? error : rc_error_str(result));
		else
			note(LW_CHEEVOS_NOTE_PROBLEM, "Login failed (see the log)",
			     "RetroAchievements login failed: %s", error ? error : rc_error_str(result));
		return;
	}
	ra.login = LW_CHEEVOS_LOGGED_IN;
	ra.login_error = LW_CHEEVOS_LOGIN_OK;
	if (ra.login_retries)
		LW_LOGI(MOD, "login retry %u answered: logged in", ra.login_retries);
	stop_login_retry(); /* rc_client keeps the token now */
	if (ra.state == LW_CHEEVOS_LOGGING_IN || ra.state == LW_CHEEVOS_FAILED ||
	    ra.state == LW_CHEEVOS_LOGGED_OUT)
		ra.state = LW_CHEEVOS_LOGGED_IN;
	snprintf(screen, sizeof screen, "Logged in as %s", user->display_name);
	if (by_password)
		LW_LOGI(MOD, "Logged in as %s (%u points, casual)", user->display_name,
		        (unsigned)user->score_softcore);
	else
		note(LW_CHEEVOS_NOTE_INFO, screen, "Logged in as %s (%u points, casual)",
		     user->display_name, (unsigned)user->score_softcore);
	if (ra.password_login && ra.hooks.save_token)
		ra.hooks.save_token(ra.hooks.user, user->username, user->token);
	ra.password_login = false;
	/* A game that waited for this login (none at first, or a failed one). */
	if (ra.wanted && !ra.load_started && !ra.disabled)
		start_load();
}

/* From either thread (the loader's, if building the set fails): kept for
 * lw_cheevos_poll, which reports it on the main thread (finish_load). */
static void RC_CCONV load_done(int result, const char *error, rc_client_t *client, void *userdata)
{
	(void)client;
	(void)userdata;
	if (result == RC_ABORTED)
		return; /* an unloaded game's: logged by lw_cheevos_unload_game */
	lock();
	ra.load_pending = true;
	ra.load_result = result;
	snprintf(ra.load_error, sizeof ra.load_error, "%s", error ? error : "");
	unlock();
}

/* Main thread: the game loaded, or why not. error: "" for none. */
static void finish_load(int result, const char *error)
{
	const rc_client_game_t *game = rc_client_get_game_info(ra.client);
	rc_client_user_game_summary_t summary;
	char screen[64];

	if (!error[0])
		error = NULL;
	if (result == RC_ABORTED) { /* unloaded first (lw_cheevos_unload_game) */
		LW_LOGD(MOD, "the game's loading was cancelled");
		return;
	}
	if (result != RC_OK && result != RC_NO_GAME_LOADED)
		ra.load_started = false; /* the next successful login tries again */
	/* No answer for the game's set (#92; a real Wii's request was cut 3 s
	 * in): tried again a few times, as if the game had just started. */
	if (result == RC_NO_RESPONSE && exiting()) {
		LW_LOGI(MOD, "the game's achievements were cancelled by the exit: no retry");
		ra.state = ra.login;
		return;
	}
	if (result == RC_NO_RESPONSE && ra.wanted && !ra.disabled && ra.load_retries < LOAD_RETRIES) {
		uint32_t pause = retry_pause(LOAD_RETRY_MS, ra.load_retries, (uint32_t)-1);
		char in[24];

		ra.load_retry = true;
		ra.load_retry_at = lw_log_now_ms() + pause;
		ra.state = LW_CHEEVOS_LOADING;
		LW_LOGI(MOD, "the game's achievements got no answer (%s): trying again in %s",
		        error ? error : rc_error_str(result), pause_text(in, sizeof in, pause));
		return;
	}
	if (result == RC_NO_RESPONSE && ra.load_retries)
		LW_LOGI(MOD, "the game's achievements got no answer after %u retries: given up",
		        ra.load_retries);
	if (result == RC_OK)
		ra.load_retries = 0;
	if (result == RC_NO_GAME_LOADED || (result == RC_OK && game && game->id == 0)) {
		ra.state = LW_CHEEVOS_NO_GAME;
		note(LW_CHEEVOS_NOTE_PROBLEM, "No achievements for this game",
		     "This game has no achievements (not recognised)");
		return;
	}
	if (result == RC_LOGIN_REQUIRED && ra.state == LW_CHEEVOS_FAILED) {
		/* The login failed and said so: one message for the player. */
		LW_LOGD(MOD, "game not loaded: no login");
		return;
	}
	if (result != RC_OK || !game) {
		ra.state = LW_CHEEVOS_FAILED;
		note(LW_CHEEVOS_NOTE_PROBLEM, "Achievements unavailable", "Achievements unavailable: %s",
		     error ? error : rc_error_str(result));
		return;
	}
	ra.state = LW_CHEEVOS_ACTIVE;
	rc_client_get_user_game_summary(ra.client, &summary);
	LW_LOGI(MOD, "game %u, hash %s", (unsigned)game->id, game->hash);
	snprintf(screen, sizeof screen, "%u of %u achievements unlocked",
	         (unsigned)summary.num_unlocked_achievements, (unsigned)summary.num_core_achievements);
	note(LW_CHEEVOS_NOTE_INFO, screen, "%s: %u of %u achievements unlocked", game->title,
	     (unsigned)summary.num_unlocked_achievements, (unsigned)summary.num_core_achievements);
}

/* ---- API --------------------------------------------------------------- */

bool lw_cheevos_init(const char *host, const struct lw_cheevos_hooks *hooks)
{
	struct lw_http_url url;

	memset(&ra, 0, sizeof ra);
	if (!host)
		host = LW_CHEEVOS_DEFAULT_HOST;
	if (!lw_http_parse_url(host, &url)) {
		LW_LOGE(MOD, "invalid RetroAchievements host (http:// only): %s", host);
		return false;
	}
	ra.client = rc_client_create(read_memory, server_call);
	if (!ra.client) {
		LW_LOGE(MOD, "out of memory");
		return false;
	}
	if (hooks)
		ra.hooks = *hooks;
	ra.state = ra.login = LW_CHEEVOS_LOGGED_OUT; /* until a login starts */
	/* rc_client's messages carry no level. With debug on for "ra", all of
	 * them, as 'D'; otherwise only its warnings and errors, as 'W' (its
	 * info lines are steps of its own work: our own lines say what
	 * matters). */
	if (lw_log_enabled(MOD, 'D')) {
		ra.log_level = 'D';
		rc_client_enable_logging(ra.client, RC_CLIENT_LOG_LEVEL_VERBOSE, client_log);
	} else if (lw_log_enabled(MOD, 'W')) {
		ra.log_level = 'W';
		rc_client_enable_logging(ra.client, RC_CLIENT_LOG_LEVEL_WARN, client_log);
	}
	rc_client_set_event_handler(ra.client, event_handler);
	rc_client_set_host(ra.client, host);
	rc_client_set_hardcore_enabled(ra.client, 0);
	/* The last step of loading a game (the addresses checked, the set made
	 * live) reads the core's memory: rc_client then leaves it to
	 * rc_client_do_frame or rc_client_idle, on the main thread, even when
	 * the set was built on the loader thread. */
	rc_client_set_allow_background_memory_reads(ra.client, 0);
	return true;
}

/* A User-Agent product token from s: letters, digits, '.', '-' and '_'
 * kept; parentheses dropped; a run of spaces becomes one sep (none at the
 * ends, none left dangling where the token is cut); anything else becomes
 * '_'. */
static void ua_token(char *out, size_t cap, const char *s, char sep, bool lower)
{
	size_t i = 0;
	bool gap = false;

	for (; *s && i + 1 < cap; s++) {
		char c = *s;

		if (c == '(' || c == ')')
			continue;
		if (isspace((unsigned char)c)) {
			gap = i > 0;
			continue;
		}
		if (gap) {
			if (i + 2 >= cap)
				break;
			out[i++] = sep;
			gap = false;
		}
		if (!isalnum((unsigned char)c) && c != '.' && c != '-' && c != '_')
			c = '_';
		out[i++] = lower ? (char)tolower((unsigned char)c) : c;
	}
	out[i] = '\0';
}

size_t lw_cheevos_user_agent(char *buf, size_t cap, const char *platform)
{
	struct lw_core_info core;
	char name[48], version[48], clause[48];
	int n;

	lw_frontend_core_info(&core);
	/* "Gambatte", "v0.5.0-netlink b14881d" -> "gambatte_libretro/v0.5.0-netlink-b14881d";
	 * "FCEUmm", "(SVN) fb919fb" -> "fceumm_libretro/SVN-fb919fb" */
	ua_token(name, sizeof name, core.name ? core.name : "", '_', true);
	if (!name[0])
		strcpy(name, "core");
	ua_token(version, sizeof version, core.version ? core.version : "", '-', false);
	if (!version[0])
		strcpy(version, "0");
	clause[0] = '\0';
	rc_client_get_user_agent_clause(ra.client, clause, sizeof clause);
	n = snprintf(buf, cap, "LuWii/%s (%s) %s_libretro/%s %s", LW_VERSION, platform, name, version,
	             clause);
	return n < 0 ? 0 : (size_t)n;
}

void lw_cheevos_attach_http(struct lw_http_queue *queue)
{
	ra.http = queue;
}

void lw_cheevos_attach_threads(const struct lw_cheevos_threads *t)
{
	if (!ra.client || !t || !t->lock || !t->unlock || !t->start || !t->join)
		return;
	ra.threads = *t;
	ra.has_threads = true;
}

void lw_cheevos_test_slow_set(unsigned ms)
{
	test_slow_set_ms = ms;
}

void lw_cheevos_test_retry(unsigned ms)
{
	test_retry_ms = ms;
}

void lw_cheevos_hold_retries(bool hold)
{
	ra.retries_held = hold;
}

bool lw_cheevos_retrying(void)
{
	return ra.client && (ra.login_retry || ra.load_retry);
}

static void begin_token_login(const char *username, const char *token)
{
	ra.state = ra.login = LW_CHEEVOS_LOGGING_IN;
	ra.login_error = LW_CHEEVOS_LOGIN_OK;
	ra.password_login = false;
	if (!ra.login_retries)
		LW_LOGI(MOD, "logging in as %s (stored token)", username);
	rc_client_begin_login_with_token(ra.client, username, token, login_done, NULL);
}

void lw_cheevos_login_token(const char *username, const char *token)
{
	if (!ra.client)
		return;
	stop_login_retry();
	/* Kept for a retry after no answer (#92); too long: no retry. */
	if (strlen(username) < sizeof ra.retry_user && strlen(token) < sizeof ra.retry_token) {
		memcpy(ra.retry_user, username, strlen(username) + 1);
		memcpy(ra.retry_token, token, strlen(token) + 1);
	}
	begin_token_login(username, token);
}

bool lw_cheevos_login_password(const char *username, const char *password)
{
	if (!ra.client)
		return false;
	/* A login under way (a background retry of the stored token, #92):
	 * rc_client would refuse a second one, and aborting the first is not
	 * safe (its late answer would be taken as this one's). The caller
	 * says "wait". */
	if (ra.login == LW_CHEEVOS_LOGGING_IN) {
		LW_LOGI(MOD, "a login is under way: the password login was not sent");
		return false;
	}
	/* Typed by the user: it replaces the stored token's retries (#92). */
	stop_login_retry();
	ra.state = ra.login = LW_CHEEVOS_LOGGING_IN;
	ra.login_error = LW_CHEEVOS_LOGIN_OK;
	ra.password_login = true;
	LW_LOGI(MOD, "logging in as %s (password)", username);
	rc_client_begin_login_with_password(ra.client, username, password, login_done, NULL);
	return true;
}

static void start_load(void)
{
	ra.load_retry = false; /* this is it */
	ra.load_started = true;
	ra.state = LW_CHEEVOS_LOADING;
	ra.cancelled_load = false; /* the last game's cancellation, if never reported */
	ra.memory_console = 0; /* rebuilt for the new game */
	ra.memory_ready = false;
	rc_client_begin_identify_and_load_game(ra.client, RC_CONSOLE_UNKNOWN, ra.game_path,
	                                       (const uint8_t *)ra.game_data, ra.game_size,
	                                       load_done, NULL);
}

void lw_cheevos_load_game(const char *path, const void *data, size_t size)
{
	if (!ra.client)
		return;
	ra.wanted = true;
	ra.load_started = false;
	ra.load_retry = false;
	ra.load_retries = 0;
	snprintf(ra.game_path, sizeof ra.game_path, "%s", path ? path : "");
	ra.game_data = data;
	ra.game_size = size;
	if (ra.disabled)
		return;
	if (ra.login == LW_CHEEVOS_LOGGED_OUT || ra.login == LW_CHEEVOS_FAILED) {
		LW_LOGD(MOD, "the game's achievements wait for a login");
		return;
	}
	start_load();
}

/* rc_client forgets the game (see lw_cheevos_unload_game); wanted stays. */
static void unload(void)
{
	int loader;

	if (!ra.client)
		return;
	/* The loader works on rc_client's load of this game: let it finish. */
	lock();
	loader = ra.loader;
	unlock();
	if (loader != LOADER_IDLE) {
		if (loader == LOADER_RUNNING)
			LW_LOGI(MOD, "waiting for the achievement set being prepared");
		ra.threads.join(ra.threads.user);
		lock();
		ra.loader = LOADER_IDLE;
		unlock();
	}
	if (ra.state == LW_CHEEVOS_LOADING && !ra.load_retry) { /* a retry waiting is no load */
		ra.cancelled_load = true;
		LW_LOGI(MOD, "the game's achievements were still loading: cancelled");
	}
	rc_client_unload_game(ra.client); /* a load under way is aborted */
	lock();
	ra.load_pending = false; /* this game's result, never reported now */
	unlock();
	ra.memory_console = 0;
	ra.memory_ready = false;
	ra.load_started = false;
	ra.load_retry = false;
	ra.state = ra.login;
}

void lw_cheevos_unload_game(void)
{
	if (!ra.client)
		return;
	unload();
	ra.wanted = false;
	ra.game_data = NULL;
	LW_LOGI(MOD, "game unloaded");
}

void lw_cheevos_set_enabled(bool on)
{
	if (!ra.client || ra.disabled == !on)
		return;
	ra.disabled = !on;
	if (!on) {
		unload();
		LW_LOGI(MOD, "achievements turned off");
		return;
	}
	LW_LOGI(MOD, "achievements turned on");
	ra.load_retries = 0;
	if (ra.login_retry)
		ra.login_retry_at = lw_log_now_ms(); /* the login's retry, held while off: now */
	if (ra.wanted && ra.login == LW_CHEEVOS_LOGGED_IN)
		start_load();
}

void lw_cheevos_logout(void)
{
	const rc_client_user_t *user;

	if (!ra.client)
		return;
	user = rc_client_get_user_info(ra.client);
	LW_LOGI(MOD, "logging %s out", user && user->display_name ? user->display_name : "the user");
	unload();
	rc_client_logout(ra.client);
	stop_login_retry();
	ra.password_login = false;
	ra.login_error = LW_CHEEVOS_LOGIN_OK;
	ra.state = ra.login = LW_CHEEVOS_LOGGED_OUT;
}

void lw_cheevos_cancel_login(void)
{
	if (!ra.client || ra.login != LW_CHEEVOS_LOGGING_IN)
		return;
	LW_LOGI(MOD, "login cancelled");
	unload();
	rc_client_logout(ra.client); /* the answer comes as RC_ABORTED */
	stop_login_retry();
	ra.password_login = false;
	ra.login_error = LW_CHEEVOS_LOGIN_OK;
	ra.state = ra.login = LW_CHEEVOS_LOGGED_OUT;
}

void lw_cheevos_reset(void)
{
	if (ra.client)
		rc_client_reset(ra.client);
}

bool lw_cheevos_hardcore(void)
{
	return ra.client && rc_client_get_hardcore_enabled(ra.client);
}

size_t lw_cheevos_progress_size(void)
{
	return ra.client ? rc_client_progress_size(ra.client) : 0;
}

bool lw_cheevos_progress_save(void *data, size_t size)
{
	int r;

	if (!ra.client || !size)
		return false;
	r = rc_client_serialize_progress_sized(ra.client, data, size);
	if (r != RC_OK) {
		LW_LOGW(MOD, "the achievements' progress could not be saved: %s", rc_error_str(r));
		return false;
	}
	return true;
}

void lw_cheevos_progress_load(const void *data, size_t size)
{
	int r;

	if (!ra.client || !rc_client_is_game_loaded(ra.client))
		return;
	r = rc_client_deserialize_progress_sized(ra.client, data, data ? size : 0);
	if (r != RC_OK)
		LW_LOGW(MOD, "the achievements' progress in the state could not be read (%s): "
		             "they start over",
		        rc_error_str(r));
	else if (!data)
		LW_LOGI(MOD, "a state with no achievements' progress: they start over");
	if (r != RC_OK && data)
		(void)rc_client_deserialize_progress_sized(ra.client, NULL, 0);
}

void lw_cheevos_summary(struct lw_cheevos_summary *out)
{
	const rc_client_user_t *user;

	memset(out, 0, sizeof *out);
	out->state = ra.client ? ra.state : LW_CHEEVOS_OFF;
	if (!ra.client)
		return;
	out->enabled = !ra.disabled;
	out->logged_in = ra.login == LW_CHEEVOS_LOGGED_IN;
	out->logging_in = ra.login == LW_CHEEVOS_LOGGING_IN; /* state may say LOADING meanwhile */
	out->login_retrying = ra.login_retry;
	out->login_error = ra.state == LW_CHEEVOS_FAILED ? ra.login_error : LW_CHEEVOS_LOGIN_OK;
	user = rc_client_get_user_info(ra.client);
	if (user && user->display_name)
		snprintf(out->user, sizeof out->user, "%s", user->display_name);
	if (user)
		out->points = user->score_softcore;
	if (ra.state == LW_CHEEVOS_ACTIVE) {
		rc_client_user_game_summary_t summary;

		rc_client_get_user_game_summary(ra.client, &summary);
		out->unlocked = summary.num_unlocked_achievements;
		out->total = summary.num_core_achievements;
	}
}

static bool load_pending(int *result)
{
	bool pending;

	lock();
	pending = ra.load_pending;
	*result = ra.load_result;
	unlock();
	return pending;
}

/* After rc_client_do_frame or rc_client_idle: if the game's set was made
 * live in that call (the last step of loading it, on the main thread: a
 * successful load is reported only from there), how long it took. */
static void log_made_live(bool was_pending, uint32_t start)
{
	int result;

	if (!was_pending && load_pending(&result) && result == RC_OK)
		LW_LOGI(MOD, "achievement set made live in %lu ms on the game's thread",
		        (unsigned long)(lw_log_now_ms() - start));
}

void lw_cheevos_do_frame(void)
{
	bool was;
	int result;
	uint32_t start;

	if (!ra.client)
		return;
	was = load_pending(&result);
	start = lw_log_now_ms();
	rc_client_do_frame(ra.client);
	log_made_live(was, start);
}

/* The oldest request waiting for room in the queue. */
static struct call *oldest_waiting(void)
{
	struct call *best = NULL;
	size_t i;

	for (i = 0; i < CALLS; i++) {
		struct call *c = &ra.calls[i];

		if (c->state == CALL_WAITING && (!best || (int32_t)(c->seq - best->seq) < 0))
			best = c;
	}
	return best;
}

/* Main thread, from lw_cheevos_poll: the retries that are due (#92), each
 * logged once. */
static void retries_due(void)
{
	uint32_t now = lw_log_now_ms();

	/* Not while achievements are off (nothing is sent then), nor while
	 * the keyboard is open (its own login comes): kept for later. */
	if (ra.login_retry && ra.login == LW_CHEEVOS_FAILED && !ra.disabled && !ra.retries_held &&
	    (int32_t)(now - ra.login_retry_at) >= 0) {
		ra.login_retries++;
		LW_LOGI(MOD, "trying the RetroAchievements login again (retry %u)", ra.login_retries);
		begin_token_login(ra.retry_user, ra.retry_token);
		return; /* one thing at a time: the game's set comes after the login */
	}
	if (ra.load_retry && (int32_t)(now - ra.load_retry_at) >= 0) {
		ra.load_retry = false;
		if (!ra.wanted || ra.disabled || ra.load_started || ra.login != LW_CHEEVOS_LOGGED_IN)
			return; /* gone, off, or loading already: nothing to retry */
		ra.load_retries++;
		LW_LOGI(MOD, "loading the game's achievements again (retry %u of %u)", ra.load_retries,
		        LOAD_RETRIES);
		start_load();
	}
}

void lw_cheevos_poll(void)
{
	struct call *c;
	bool closed, pending, failed;
	int result;
	char error[sizeof ra.load_error];
	size_t i;

	if (!ra.client)
		return;
	reap_loader();
	retries_due();
	if (ra.http) {
		lw_http_queue_poll(ra.http);
		while (lw_http_queue_room(ra.http) > 0) {
			char *copy = NULL;
			size_t copy_len = 0;
			const char *post, *type;

			lock();
			c = oldest_waiting();
			if (c) {
				copy = c->copy;
				copy_len = c->copy_len;
				c->copy = NULL;
				c->state = CALL_SENT; /* submit says which */
			}
			unlock();
			if (!c)
				break;
			post = c->has_post ? copy + strlen(copy) + 1 : NULL;
			type = c->has_type ? (post ? post : copy) + strlen(post ? post : copy) + 1 : NULL;
			submit(c, copy, post, type);
			free_copy(copy, copy_len);
		}
	}
	closed = !ra.http || lw_http_queue_is_closed(ra.http);
	for (i = 0; i < CALLS; i++) {
		struct lw_http_response res;

		c = &ra.calls[i];
		lock();
		if (c->state == CALL_WAITING && closed) {
			free_copy(c->copy, c->copy_len);
			c->copy = NULL;
			c->state = CALL_FAILED;
		}
		failed = c->state == CALL_FAILED;
		unlock();
		if (!failed)
			continue;
		memset(&res, 0, sizeof res);
		res.error = "request not sent (HTTP queue closed or request too long)";
		on_http_done(c, &res);
	}
	lock();
	pending = ra.load_pending;
	ra.load_pending = false;
	result = ra.load_result;
	memcpy(error, ra.load_error, sizeof error);
	unlock();
	if (pending)
		finish_load(result, error);
}

void lw_cheevos_idle(void)
{
	bool was;
	int result;
	uint32_t start;

	if (!ra.client)
		return;
	was = load_pending(&result);
	start = lw_log_now_ms();
	rc_client_idle(ra.client);
	log_made_live(was, start);
}

enum lw_cheevos_state lw_cheevos_state(void)
{
	return ra.state;
}

bool lw_cheevos_network_busy(void)
{
	bool busy;
	size_t i;

	lock();
	busy = ra.offline;
	for (i = 0; i < CALLS && !busy; i++)
		busy = ra.calls[i].state != CALL_FREE;
	unlock();
	return busy;
}

bool lw_cheevos_busy(void)
{
	bool busy;
	size_t i;

	lock();
	busy = ra.loader != LOADER_IDLE || ra.offline;
	for (i = 0; i < CALLS && !busy; i++)
		busy = ra.calls[i].state != CALL_FREE;
	unlock();
	return busy;
}

/* From deinit on: every scheduled retry is due now. */
static rc_clock_t RC_CCONV end_of_time(const rc_client_t *client)
{
	(void)client;
	return (rc_clock_t)1 << 62;
}

void lw_cheevos_deinit(void)
{
	/* Final, as the server would say it: rc_client gives up the request
	 * and frees what it kept for it (a network error would be retried). */
	static const char final_answer[] =
	    "{\"Success\":false,\"Error\":\"not sent: LuWii closed first\"}";
	size_t i, rounds;
	int loader;

	if (!ra.client)
		return;
	/* The loader cannot be stopped halfway: wait for it, so that nothing
	 * runs on its thread from here on. */
	lock();
	loader = ra.loader;
	unlock();
	if (loader != LOADER_IDLE) {
		if (loader == LOADER_RUNNING)
			LW_LOGI(MOD, "waiting for the achievement set being prepared");
		ra.threads.join(ra.threads.user);
		ra.loader = LOADER_IDLE;
	}
	/* Requests never answered, and unlocks waiting to be retried, still
	 * hold rc_client's data, which rc_client_destroy would not free: run
	 * the retries now (with no queue they fail at once) and answer every
	 * request with a final error. An answer may ask again: a few rounds
	 * settle it. The unlocks are not lost on the server's side: never
	 * recorded there, they can be earned again next time. */
	ra.http = NULL;
	ra.closing = true;
	rc_client_set_get_time_millisecs_function(ra.client, end_of_time);
	for (rounds = 0; rounds < 8; rounds++) {
		bool any = false;

		rc_client_idle(ra.client);
		for (i = 0; i < CALLS; i++) {
			struct call *c = &ra.calls[i];
			rc_client_server_callback_t callback = c->callback;
			void *data = c->callback_data;
			rc_api_server_response_t response;

			if (c->state == CALL_FREE)
				continue;
			any = true;
			free_call(c);
			memset(&response, 0, sizeof response);
			response.body = final_answer;
			response.body_length = sizeof final_answer - 1;
			response.http_status_code = 400;
			callback(&response, data);
		}
		if (!any)
			break;
	}
	rc_client_destroy(ra.client);
	stop_login_retry();
	memset(&ra, 0, sizeof ra);
}
