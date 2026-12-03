#include "core/cheevos.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
	bool has_post, has_type;
};

static struct {
	rc_client_t *client;
	struct lw_cheevos_hooks hooks;
	struct lw_http_queue *http;
	enum lw_cheevos_state state;
	bool password_login;
	bool memory_ready;
	uint32_t memory_console; /* the system the map was built for; 0: none */
	bool offline; /* an unlock failed and waits for a retry */
	rc_libretro_memory_regions_t memory;
	struct call calls[CALLS];
	uint32_t next_seq;
	bool closing; /* in deinit: answers are made up, not the server's */
	char log_level; /* the letter rc_client's messages are logged with */
} ra;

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
	char clean[512];

	(void)client;
	lw_http_redact(clean, sizeof clean, message, strlen(message));
	/* While closing, its complaints are about the answers made up in
	 * deinit (a ping "not sent"): debug only, not a warning on every exit. */
	lw_log(MOD, ra.closing ? 'D' : ra.log_level, "rc_client: %s", clean);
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

static void free_call(struct call *c)
{
	free(c->copy);
	c->copy = NULL;
	c->state = CALL_FREE;
}

static void on_http_done(void *user, const struct lw_http_response *res)
{
	struct call *c = user;
	rc_api_server_response_t response;
	rc_client_server_callback_t callback = c->callback;
	void *data = c->callback_data;

	/* Free the record first: the callback may ask for another request. */
	free_call(c);
	memset(&response, 0, sizeof response);
	if (res->error) {
		/* Never reached the server, or the answer was cut: rc_client
		 * retries these (an unlock is kept until it gets through). */
		response.body = res->error;
		response.body_length = strlen(res->error);
		response.http_status_code = RC_API_SERVER_RESPONSE_RETRYABLE_CLIENT_ERROR;
	} else {
		response.body = res->body;
		response.body_length = res->body_len;
		response.http_status_code = res->status;
	}
	callback(&response, data);
}

static void submit(struct call *c, const char *url, const char *post, const char *type)
{
	if (lw_http_queue_submit(ra.http, url, post, post ? strlen(post) : 0, type, on_http_done, c))
		c->state = CALL_SENT;
	else
		c->state = CALL_FAILED; /* too long, say: reported by the next poll */
}

/* Copies the request to send it when the queue has room. */
static bool keep_for_later(struct call *c, const rc_api_request_t *request)
{
	size_t lu = strlen(request->url) + 1;
	size_t lp = request->post_data ? strlen(request->post_data) + 1 : 0;
	size_t lt = request->content_type ? strlen(request->content_type) + 1 : 0;

	c->copy = malloc(lu + lp + lt);
	if (!c->copy)
		return false;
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

static void RC_CCONV server_call(const rc_api_request_t *request,
                                 rc_client_server_callback_t callback, void *callback_data,
                                 rc_client_t *client)
{
	struct call *c = NULL;
	size_t i;

	(void)client;
	for (i = 0; i < CALLS; i++) {
		if (ra.calls[i].state == CALL_FREE) {
			c = &ra.calls[i];
			break;
		}
	}
	if (!c) {
		/* CALLS requests unanswered at once: report this one right away
		 * (rc_client retries it) rather than lose its callback. */
		rc_api_server_response_t response;

		LW_LOGE(MOD, "more than %d requests waiting", CALLS);
		memset(&response, 0, sizeof response);
		response.body = "too many requests";
		response.body_length = strlen(response.body);
		response.http_status_code = RC_API_SERVER_RESPONSE_RETRYABLE_CLIENT_ERROR;
		callback(&response, callback_data);
		return;
	}
	c->callback = callback;
	c->callback_data = callback_data;
	c->copy = NULL;
	if (ra.http && lw_http_queue_room(ra.http) > 0)
		submit(c, request->url, request->post_data, request->content_type);
	else if (!ra.http || lw_http_queue_is_closed(ra.http) || !keep_for_later(c, request))
		c->state = CALL_FAILED; /* reported by the next poll, not from here */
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

static void RC_CCONV login_done(int result, const char *error, rc_client_t *client, void *userdata)
{
	const rc_client_user_t *user = rc_client_get_user_info(client);
	char screen[64];

	(void)userdata;
	if (result != RC_OK || !user) {
		ra.state = LW_CHEEVOS_FAILED;
		note(LW_CHEEVOS_NOTE_PROBLEM, "Login failed (see the log)",
		     "RetroAchievements login failed: %s", error ? error : rc_error_str(result));
		return;
	}
	if (ra.state == LW_CHEEVOS_LOGGING_IN)
		ra.state = LW_CHEEVOS_LOGGED_IN;
	snprintf(screen, sizeof screen, "Logged in as %s", user->display_name);
	note(LW_CHEEVOS_NOTE_INFO, screen, "Logged in as %s (%u points, casual)", user->display_name,
	     (unsigned)user->score_softcore);
	if (ra.password_login && ra.hooks.save_token)
		ra.hooks.save_token(ra.hooks.user, user->username, user->token);
	ra.password_login = false;
}

static void RC_CCONV load_done(int result, const char *error, rc_client_t *client, void *userdata)
{
	const rc_client_game_t *game = rc_client_get_game_info(client);
	rc_client_user_game_summary_t summary;
	char screen[64];

	(void)userdata;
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
	rc_client_get_user_game_summary(client, &summary);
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
	return true;
}

/* A User-Agent product token: at most n characters of s, anything but
 * letters, digits, '.', '-' and '_' replaced by '_'. */
static void ua_token(char *out, size_t cap, const char *s, size_t n, bool lower)
{
	size_t i;

	for (i = 0; i + 1 < cap && i < n && s[i]; i++) {
		char c = s[i];

		if (!isalnum((unsigned char)c) && c != '.' && c != '-' && c != '_')
			c = '_';
		out[i] = lower ? (char)tolower((unsigned char)c) : c;
	}
	out[i] = '\0';
}

size_t lw_cheevos_user_agent(char *buf, size_t cap, const char *platform)
{
	struct lw_core_info core;
	char name[48], version[48], clause[48];
	const char *v, *space;
	int n;

	lw_frontend_core_info(&core);
	/* "Gambatte", "v0.5.0-netlink b14881d" -> "gambatte_libretro/v0.5.0-netlink" */
	ua_token(name, sizeof name, core.name ? core.name : "core", (size_t)-1, true);
	v = core.version ? core.version : "0";
	space = strchr(v, ' ');
	ua_token(version, sizeof version, v, space ? (size_t)(space - v) : strlen(v), false);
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

void lw_cheevos_login_token(const char *username, const char *token)
{
	if (!ra.client)
		return;
	ra.state = LW_CHEEVOS_LOGGING_IN;
	ra.password_login = false;
	LW_LOGI(MOD, "logging in as %s (stored token)", username);
	rc_client_begin_login_with_token(ra.client, username, token, login_done, NULL);
}

void lw_cheevos_login_password(const char *username, const char *password)
{
	if (!ra.client)
		return;
	ra.state = LW_CHEEVOS_LOGGING_IN;
	ra.password_login = true;
	LW_LOGI(MOD, "logging in as %s (password)", username);
	rc_client_begin_login_with_password(ra.client, username, password, login_done, NULL);
}

void lw_cheevos_load_game(const char *path, const void *data, size_t size)
{
	if (!ra.client || ra.state == LW_CHEEVOS_FAILED)
		return;
	ra.state = LW_CHEEVOS_LOADING;
	ra.memory_console = 0; /* rebuilt for the new game */
	ra.memory_ready = false;
	rc_client_begin_identify_and_load_game(ra.client, RC_CONSOLE_UNKNOWN, path,
	                                       (const uint8_t *)data, size, load_done, NULL);
}

void lw_cheevos_do_frame(void)
{
	if (ra.client)
		rc_client_do_frame(ra.client);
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

void lw_cheevos_poll(void)
{
	struct call *c;
	size_t i;

	if (ra.http) {
		lw_http_queue_poll(ra.http);
		while (lw_http_queue_room(ra.http) > 0 && (c = oldest_waiting()) != NULL) {
			char *copy = c->copy;
			const char *post = c->has_post ? copy + strlen(copy) + 1 : NULL;
			const char *type = c->has_type ? (post ? post : copy) + strlen(post ? post : copy) + 1
			                               : NULL;

			c->copy = NULL;
			submit(c, copy, post, type);
			free(copy);
		}
	}
	for (i = 0; i < CALLS; i++) {
		struct lw_http_response res;

		c = &ra.calls[i];
		if (c->state == CALL_WAITING && (!ra.http || lw_http_queue_is_closed(ra.http)))
			c->state = CALL_FAILED;
		if (c->state != CALL_FAILED)
			continue;
		memset(&res, 0, sizeof res);
		res.error = "request not sent (HTTP queue closed or request too long)";
		on_http_done(c, &res);
	}
}

void lw_cheevos_idle(void)
{
	if (ra.client)
		rc_client_idle(ra.client);
}

enum lw_cheevos_state lw_cheevos_state(void)
{
	return ra.state;
}

bool lw_cheevos_busy(void)
{
	size_t i;

	for (i = 0; i < CALLS; i++)
		if (ra.calls[i].state != CALL_FREE)
			return true;
	return ra.offline;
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

	if (!ra.client)
		return;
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
	memset(&ra, 0, sizeof ra);
}
