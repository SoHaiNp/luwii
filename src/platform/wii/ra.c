/* RetroAchievements on the Wii: the account file, the network worker
 * (net.c) and the shared achievement logic (core/cheevos.h).
 *
 * The account file, luwii/retroachievements.cfg, holds the user name and
 * the login token, never the password. It is written by a login on the
 * Wii's own keyboard (the HOME menu's Achievements screen, #80: the password
 * goes to the server once, in plain HTTP, and is wiped), or copied from the
 * PC after --ra-login there. Log out deletes it. Without it, achievements
 * wait for a login (an info line in the log, not an error), and the network
 * is not brought up until one is asked for: a player without an account
 * never has the Wii's network started.
 *
 * The file is written as core/save_file.h writes saves (a temporary file,
 * then the swap): a power cut never leaves half a token. A temporary file
 * alone (the cut came between the delete and the rename) is put in place
 * when read.
 */
#include "platform/wii/wii.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <gccore.h>
#include <ogc/lwp_watchdog.h>

#include "core/cheevos.h"
#include "core/cheevos_account.h"
#include "core/log.h"
#include "core/osd.h"
#include "core/save_file.h"
#include "platform/wii/net.h"

#define MOD "ra"
#define PATH_MAX_LEN 512
/* How long the exit waits for the network worker to finish. */
#define STOP_WAIT_MS 3000
/* The loader thread (core/cheevos.h, #87): below the main thread (64), the
 * network (48) and the card writers (40), so it only gets the time they
 * leave idle. 0x80: no time slicing, as the others. */
#define LOADER_PRIORITY 30
#define LOADER_NO_TIMESLICE 0x80
/* rcheevos' parsers keep little on the stack; its data goes to the heap. */
#define LOADER_STACK (64 * 1024)

static struct lw_http_wii http;
static struct lw_http_config http_config;
static char user_agent[LW_HTTP_QUEUE_AGENT_MAX];
static bool started, net_started;
static char account_path[PATH_MAX_LEN];
static char last_user[LW_CHEEVOS_USER_MAX]; /* the account's, kept after a log out */
static bool token_saved;
static bool loader_off; /* --test-set-inline */
static bool loader_lock_made;
static mutex_t loader_mutex;
static lwp_t loader_thread;
static void (*loader_fn)(void *arg);
static void *loader_arg;

static void on_note(void *user, const struct lw_cheevos_message *msg)
{
	(void)user;
	lw_osd_push_cheevos(msg);
}

static void loader_lock(void *user)
{
	(void)user;
	LWP_MutexLock(loader_mutex);
}

static void loader_unlock(void *user)
{
	(void)user;
	LWP_MutexUnlock(loader_mutex);
}

static void *loader_entry(void *unused)
{
	(void)unused;
	loader_fn(loader_arg);
	return NULL;
}

static bool loader_start(void *user, void (*fn)(void *arg), void *arg)
{
	(void)user;
	loader_fn = fn;
	loader_arg = arg;
	if (LWP_CreateThread(&loader_thread, loader_entry, NULL, NULL, LOADER_STACK,
	                     LOADER_PRIORITY | LOADER_NO_TIMESLICE) < 0)
		return false;
	lw_wii_crash_thread(loader_thread, "achievement set");
	return true;
}

static void loader_join(void *user)
{
	(void)user;
	LWP_JoinThread(loader_thread, NULL);
}

/* After the network worker started (it installs the log lock). Without
 * the thread, the set is built on the game's thread, as before #87. */
static void attach_loader(void)
{
	const struct lw_cheevos_threads threads = { NULL, loader_lock, loader_unlock, loader_start,
	                                            loader_join };

	if (loader_off) {
		LW_LOGI(MOD, "--test-set-inline: the achievement set is built on the game's thread");
		return;
	}
	if (LWP_MutexInit(&loader_mutex, false) < 0) {
		LW_LOGW(MOD, "no lock for the loader thread: the achievement set is built on the "
		             "game's thread");
		return;
	}
	loader_lock_made = true;
	lw_cheevos_attach_threads(&threads);
}

void lw_wii_ra_test_inline(void)
{
	loader_off = true;
}

/* The account file's temporary copy alone: a write cut between the delete
 * and the rename (core/save_file.h). It is whole: put it in place. */
static void finish_cut_write(const char *path)
{
	char tmp[PATH_MAX_LEN + 8];
	FILE *f;

	snprintf(tmp, sizeof tmp, "%s.tmp", path);
	f = fopen(path, "rb");
	if (f) {
		fclose(f);
		return;
	}
	f = fopen(tmp, "rb");
	if (!f)
		return;
	fclose(f);
	if (rename(tmp, path) == 0)
		LW_LOGI(MOD, "%s: the last write was cut short; its new copy put in place", path);
	else
		LW_LOGW(MOD, "cannot rename %s: %s", tmp, strerror(errno));
}

/* base/retroachievements.cfg: user and token. false (and a log line) if
 * there is none or it is unusable. */
static bool read_account(const char *path, char *user, char *token)
{
	char text[512];
	size_t n;
	FILE *f;
	bool ok;

	finish_cut_write(path);
	f = fopen(path, "rb");
	if (!f) {
		if (errno == ENOENT)
			LW_LOGI(MOD, "no %s: not logged in (log in from the HOME menu's Achievements "
			             "screen, or copy the PC's retroachievements.cfg there)", path);
		else
			LW_LOGW(MOD, "cannot read %s: %s", path, strerror(errno));
		return false;
	}
	n = fread(text, 1, sizeof text - 1, f);
	fclose(f);
	text[n] = '\0';
	ok = lw_cheevos_parse_account(text, user, LW_CHEEVOS_USER_MAX, token, LW_CHEEVOS_TOKEN_MAX);
	lw_cheevos_wipe(text, sizeof text);
	if (!ok)
		LW_LOGW(MOD, "%s: expected user= and token= lines: not logged in", path);
	return ok;
}

/* After a login with the password: the token, for the next logins. */
static void save_token(void *user, const char *username, const char *token)
{
	char text[LW_CHEEVOS_USER_MAX + LW_CHEEVOS_TOKEN_MAX + 128];
	size_t len = lw_cheevos_format_account(text, sizeof text, username, token);

	(void)user;
	token_saved = len && lw_save_file_write(account_path, text, len);
	lw_cheevos_wipe(text, sizeof text);
	if (token_saved)
		LW_LOGI(MOD, "token saved to %s (the password was not stored)", account_path);
	else
		LW_LOGW(MOD, "the token could not be saved to %s: the next start will not be "
		             "logged in", account_path);
	snprintf(last_user, sizeof last_user, "%s", username);
}

/* The network worker, once: brings the network up, then runs the
 * requests. */
static bool start_network(void)
{
	if (net_started)
		return true;
	if (!lw_http_wii_start(&http, &http_config))
		return false;
	lw_wii_crash_thread(http.thread, "network");
	net_started = true;
	lw_cheevos_attach_http(&http.queue);
	return true;
}

bool lw_wii_ra_start(const char *base, const char *host)
{
	char user[LW_CHEEVOS_USER_MAX], token[LW_CHEEVOS_TOKEN_MAX];
	struct lw_cheevos_hooks hooks;
	bool account;

	snprintf(account_path, sizeof account_path, "%s/" LW_CHEEVOS_ACCOUNT_FILE, base);
	account = read_account(account_path, user, token);
	if (account)
		snprintf(last_user, sizeof last_user, "%s", user);
	memset(&hooks, 0, sizeof hooks);
	hooks.note = on_note;
	hooks.save_token = save_token;
	memset(&http_config, 0, sizeof http_config);
	if (!lw_cheevos_init(host, &hooks))
		goto fail;
	if (lw_cheevos_user_agent(user_agent, sizeof user_agent, "Wii") >= sizeof user_agent) {
		LW_LOGE(MOD, "User-Agent too long");
		lw_cheevos_deinit();
		goto fail;
	}
	http_config.user_agent = user_agent;
	LW_LOGI(MOD, "User-Agent: %s", user_agent);
	if (account && !start_network()) {
		lw_cheevos_deinit();
		goto fail;
	}
	started = true;
	attach_loader();
	if (account)
		lw_cheevos_login_token(user, token); /* rc_client keeps its own copy */
	lw_cheevos_wipe(token, sizeof token);
	return true;
fail:
	lw_cheevos_wipe(token, sizeof token);
	LW_LOGW(MOD, "achievements off");
	return false;
}

bool lw_wii_ra_started(void)
{
	return started;
}

bool lw_wii_ra_network_started(void)
{
	return net_started;
}

bool lw_wii_ra_login(const char *user, const char *password)
{
	if (!started || !start_network())
		return false;
	token_saved = false;
	/* Asked for now: a network that failed is brought up again with this
	 * request, not after its pause (#92). */
	lw_http_wii_retry_now();
	/* The request holds its own copy. Refused while a login is under way
	 * (home.c checks that first). */
	return lw_cheevos_login_password(user, password);
}

bool lw_wii_ra_token_saved(void)
{
	return token_saved;
}

bool lw_wii_ra_logout(void)
{
	char tmp[PATH_MAX_LEN + 8];
	bool ok = true;

	if (!started)
		return false;
	lw_cheevos_logout();
	snprintf(tmp, sizeof tmp, "%s.tmp", account_path);
	if (remove(account_path) != 0 && errno != ENOENT) {
		LW_LOGW(MOD, "cannot delete %s: %s", account_path, strerror(errno));
		ok = false;
	}
	if (remove(tmp) != 0 && errno != ENOENT) {
		LW_LOGW(MOD, "cannot delete %s: %s", tmp, strerror(errno));
		ok = false;
	}
	if (ok)
		LW_LOGI(MOD, "logged out: %s deleted", account_path);
	return ok;
}

void lw_wii_ra_game_started(void)
{
	struct lw_cheevos_summary sum;
	struct lw_cheevos_message msg;

	if (!started)
		return;
	lw_cheevos_summary(&sum);
	if (sum.state != LW_CHEEVOS_LOGGED_OUT || sum.logging_in || !sum.enabled)
		return;
	/* The popup's line holds 34 characters. */
	memset(&msg, 0, sizeof msg);
	msg.kind = LW_CHEEVOS_NOTE_INFO;
	msg.text = "not logged in: this game's achievements wait for a login (HOME menu, "
	           "Achievements)";
	msg.screen = "Not logged in: log in via HOME";
	LW_LOGI(MOD, "%s", msg.text);
	lw_osd_push_cheevos(&msg);
}

void lw_wii_ra_follow_core(void)
{
	char agent[LW_HTTP_QUEUE_AGENT_MAX];

	if (!started)
		return; /* lw_wii_ra_start makes it from the game's core */
	if (lw_cheevos_user_agent(agent, sizeof agent, "Wii") >= sizeof agent) {
		LW_LOGE(MOD, "User-Agent too long: the last one stays");
		return;
	}
	if (strcmp(agent, user_agent) == 0)
		return;
	/* The network not up yet takes it from http_config when it starts. */
	if (net_started && !lw_http_queue_set_user_agent(&http.queue, agent)) {
		LW_LOGE(MOD, "User-Agent refused: %s", agent);
		return;
	}
	memcpy(user_agent, agent, sizeof user_agent);
	LW_LOGI(MOD, "User-Agent: %s", user_agent);
}

const char *lw_wii_ra_last_user(void)
{
	return last_user;
}

bool lw_wii_ra_online(void)
{
	return started && lw_http_wii_online();
}

void lw_wii_ra_stop(unsigned flush_ms)
{
	uint32_t start;

	if (!started)
		return;
	/* Requests in flight still get their answer: an unlock just earned (or
	 * waiting for its retry), but also a login or a ping, for up to
	 * flush_ms. Without the network up there is nothing to wait for. */
	start = (uint32_t)ticks_to_millisecs(gettime());
	while (lw_cheevos_busy() && lw_http_wii_online() &&
	       (uint32_t)ticks_to_millisecs(gettime()) - start < flush_ms) {
		lw_cheevos_poll();
		lw_cheevos_idle();
		VIDEO_WaitVSync();
	}
	if (lw_cheevos_busy())
		LW_LOGW(MOD, "leaving with requests unfinished (%s)",
		        lw_http_wii_online() ? "no answer in time" : "the network is not up");
	/* Delivers the cancelled answers; a stuck worker is left behind. */
	if (net_started)
		lw_http_wii_stop(&http, STOP_WAIT_MS);
	net_started = false;
	lw_cheevos_deinit(); /* answers what is left itself, not through the queue */
	if (loader_lock_made) /* the loader was joined by lw_cheevos_deinit */
		LWP_MutexDestroy(loader_mutex);
	loader_lock_made = false;
	started = false;
}
