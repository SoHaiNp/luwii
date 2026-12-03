#include "core/cheevos.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "core/frontend.h"
#include "core/http.h"
#include "core/log.h"
#include "core/version.h"
#include "rc_client.h"
#include "rc_consoles.h"
#include "rc_libretro.h"

#define MOD "ra"
/* Requests in flight, plus refused ones waiting to be reported. */
#define CALLS (LW_HTTP_QUEUE_SLOTS * 2)

/* One request rc_client asked for. */
struct call {
	bool used;
	bool refused; /* never reached the queue: report it at the next poll */
	rc_client_server_callback_t callback;
	void *callback_data;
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
	char log_level; /* the letter rc_client's messages are logged with */
} ra;

static void note(enum lw_cheevos_note kind, const char *fmt, ...) LW_PRINTF(2, 3);

static void note(enum lw_cheevos_note kind, const char *fmt, ...)
{
	char text[256];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(text, sizeof text, fmt, ap);
	va_end(ap);
	lw_log(MOD, kind == LW_CHEEVOS_NOTE_PROBLEM ? 'W' : 'I', "%s", text);
	if (ra.hooks.note)
		ra.hooks.note(ra.hooks.user, kind, text);
}

/* ---- rc_client callbacks ---------------------------------------------- */

/* rc_client's own log, redacted all the same (it never prints the token
 * today; this keeps it so). */
static void RC_CCONV client_log(const char *message, const rc_client_t *client)
{
	char clean[512];

	(void)client;
	lw_http_redact(clean, sizeof clean, message, strlen(message));
	lw_log(MOD, ra.log_level, "rc_client: %s", clean);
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

static void on_http_done(void *user, const struct lw_http_response *res)
{
	struct call *c = user;
	rc_api_server_response_t response;
	rc_client_server_callback_t callback = c->callback;
	void *data = c->callback_data;

	/* Free the slot first: the callback may ask for another request. */
	c->used = false;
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

static void RC_CCONV server_call(const rc_api_request_t *request,
                                 rc_client_server_callback_t callback, void *callback_data,
                                 rc_client_t *client)
{
	struct call *c = NULL;
	size_t i;

	(void)client;
	for (i = 0; i < CALLS; i++) {
		if (!ra.calls[i].used) {
			c = &ra.calls[i];
			break;
		}
	}
	if (!c) {
		/* Cannot happen while the queue has fewer slots than CALLS: each
		 * answer frees its call before the next request. Report it
		 * right away rather than lose rc_client's callback. */
		rc_api_server_response_t response;

		LW_LOGE(MOD, "too many requests at once");
		memset(&response, 0, sizeof response);
		response.body = "too many requests";
		response.body_length = strlen(response.body);
		response.http_status_code = RC_API_SERVER_RESPONSE_RETRYABLE_CLIENT_ERROR;
		callback(&response, callback_data);
		return;
	}
	c->used = true;
	c->refused = false;
	c->callback = callback;
	c->callback_data = callback_data;
	if (!ra.http || !lw_http_queue_submit(ra.http, request->url, request->post_data,
	                                      request->post_data ? strlen(request->post_data) : 0,
	                                      request->content_type, on_http_done, c))
		c->refused = true; /* reported by lw_cheevos_poll, not from here */
}

static void RC_CCONV event_handler(const rc_client_event_t *event, rc_client_t *client)
{
	(void)client;
	switch (event->type) {
	case RC_CLIENT_EVENT_ACHIEVEMENT_TRIGGERED:
		note(LW_CHEEVOS_NOTE_UNLOCK, "Unlocked: %s (%u points)", event->achievement->title,
		     (unsigned)event->achievement->points);
		break;
	case RC_CLIENT_EVENT_GAME_COMPLETED:
		note(LW_CHEEVOS_NOTE_UNLOCK, "Every achievement of this game unlocked");
		break;
	case RC_CLIENT_EVENT_SERVER_ERROR:
		LW_LOGW(MOD, "server error (%s): %s", event->server_error->api,
		        event->server_error->error_message);
		break;
	case RC_CLIENT_EVENT_DISCONNECTED:
		ra.offline = true;
		note(LW_CHEEVOS_NOTE_PROBLEM, "Offline: unlocks will be sent when the connection is back");
		break;
	case RC_CLIENT_EVENT_RECONNECTED:
		ra.offline = false;
		note(LW_CHEEVOS_NOTE_INFO, "Back online: pending unlocks sent");
		break;
	default:
		LW_LOGD(MOD, "event %u", (unsigned)event->type);
		break;
	}
}

static void RC_CCONV login_done(int result, const char *error, rc_client_t *client, void *userdata)
{
	const rc_client_user_t *user = rc_client_get_user_info(client);

	(void)userdata;
	if (result != RC_OK || !user) {
		ra.state = LW_CHEEVOS_FAILED;
		note(LW_CHEEVOS_NOTE_PROBLEM, "RetroAchievements login failed: %s",
		     error ? error : rc_error_str(result));
		return;
	}
	if (ra.state == LW_CHEEVOS_LOGGING_IN)
		ra.state = LW_CHEEVOS_LOGGED_IN;
	note(LW_CHEEVOS_NOTE_INFO, "Logged in as %s (%u points, casual)", user->display_name,
	     (unsigned)user->score_softcore);
	if (ra.password_login && ra.hooks.save_token)
		ra.hooks.save_token(ra.hooks.user, user->username, user->token);
	ra.password_login = false;
}

static void RC_CCONV load_done(int result, const char *error, rc_client_t *client, void *userdata)
{
	const rc_client_game_t *game = rc_client_get_game_info(client);
	rc_client_user_game_summary_t summary;

	(void)userdata;
	if (result == RC_NO_GAME_LOADED || (result == RC_OK && game && game->id == 0)) {
		ra.state = LW_CHEEVOS_NO_GAME;
		note(LW_CHEEVOS_NOTE_PROBLEM, "This game has no achievements (not recognised)");
		return;
	}
	if (result != RC_OK || !game) {
		ra.state = LW_CHEEVOS_FAILED;
		note(LW_CHEEVOS_NOTE_PROBLEM, "Achievements unavailable: %s",
		     error ? error : rc_error_str(result));
		return;
	}
	ra.state = LW_CHEEVOS_ACTIVE;
	rc_client_get_user_game_summary(client, &summary);
	LW_LOGI(MOD, "game %u, hash %s", (unsigned)game->id, game->hash);
	note(LW_CHEEVOS_NOTE_INFO, "%s: %u of %u achievements unlocked", game->title,
	     (unsigned)summary.num_unlocked_achievements, (unsigned)summary.num_core_achievements);
}

/* ---- API --------------------------------------------------------------- */

static char level_letter(void)
{
	static const char letters[] = { 'D', 'I', 'W', 'E' };
	size_t i;

	for (i = 0; i < sizeof letters; i++)
		if (lw_log_enabled(MOD, letters[i]))
			return letters[i];
	return 'E';
}

bool lw_cheevos_init(const char *host, const struct lw_cheevos_hooks *hooks)
{
	static const int rc_levels[] = { RC_CLIENT_LOG_LEVEL_VERBOSE, RC_CLIENT_LOG_LEVEL_INFO,
	                                 RC_CLIENT_LOG_LEVEL_WARN, RC_CLIENT_LOG_LEVEL_ERROR };
	static const char letters[] = { 'D', 'I', 'W', 'E' };
	struct lw_http_url url;
	size_t i;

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
	/* rc_client logs at the level asked of the "ra" module; its messages
	 * carry no level, so they are logged with that level's letter. */
	ra.log_level = level_letter();
	for (i = 0; i < sizeof letters; i++)
		if (letters[i] == ra.log_level)
			rc_client_enable_logging(ra.client, rc_levels[i], client_log);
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

void lw_cheevos_poll(void)
{
	size_t i;

	if (ra.http)
		lw_http_queue_poll(ra.http);
	for (i = 0; i < CALLS; i++) {
		struct call *c = &ra.calls[i];
		struct lw_http_response res;

		if (!c->used || !c->refused)
			continue;
		memset(&res, 0, sizeof res);
		res.error = "request refused (HTTP queue full or closed)";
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
		if (ra.calls[i].used)
			return true;
	return ra.offline;
}

void lw_cheevos_deinit(void)
{
	size_t i, rounds;

	if (!ra.client)
		return;
	/* Refused requests still hold rc_client's callback data: report them
	 * (as final errors) so it is freed. A callback may ask again; the
	 * queue is closed by now, so a few rounds settle it. */
	ra.http = NULL;
	for (rounds = 0; rounds < 4 && lw_cheevos_busy(); rounds++) {
		for (i = 0; i < CALLS; i++) {
			struct call *c = &ra.calls[i];
			rc_api_server_response_t response;

			if (!c->used)
				continue;
			c->used = false;
			memset(&response, 0, sizeof response);
			response.body = "shutting down";
			response.body_length = strlen(response.body);
			response.http_status_code = RC_API_SERVER_RESPONSE_CLIENT_ERROR;
			c->callback(&response, c->callback_data);
		}
	}
	rc_client_destroy(ra.client);
	memset(&ra, 0, sizeof ra);
}
