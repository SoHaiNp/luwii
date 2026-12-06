/* RetroAchievements on the Wii: the account file copied from the PC, the
 * network worker (net.c) and the shared achievement logic (core/cheevos.h).
 * The Wii never sees the password: --ra-login on the PC writes
 * retroachievements.cfg (user and token), and copying it to the luwii folder
 * on the SD card turns achievements on. Without the file, the game runs
 * without them (an info line in the log, not an error).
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
static bool started;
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
	return LWP_CreateThread(&loader_thread, loader_entry, NULL, NULL, LOADER_STACK,
	                        LOADER_PRIORITY | LOADER_NO_TIMESLICE) >= 0;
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

/* base/retroachievements.cfg: user and token. false (and a log line) if
 * there is none or it is unusable. */
static bool read_account(const char *base, char *user, char *token)
{
	char path[PATH_MAX_LEN], text[512];
	size_t n;
	FILE *f;
	bool ok;

	snprintf(path, sizeof path, "%s/" LW_CHEEVOS_ACCOUNT_FILE, base);
	f = fopen(path, "rb");
	if (!f) {
		if (errno == ENOENT)
			LW_LOGI(MOD, "no %s: achievements off (log in on the PC with --ra-login, then "
			             "copy its retroachievements.cfg there)", path);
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
		LW_LOGW(MOD, "%s: expected user= and token= lines: achievements off", path);
	return ok;
}

bool lw_wii_ra_start(const char *base, const char *host)
{
	char user[LW_CHEEVOS_USER_MAX], token[LW_CHEEVOS_TOKEN_MAX];
	char agent[LW_HTTP_QUEUE_AGENT_MAX];
	struct lw_http_config config;
	struct lw_cheevos_hooks hooks;

	if (!read_account(base, user, token))
		return false;
	memset(&hooks, 0, sizeof hooks);
	hooks.note = on_note;
	memset(&config, 0, sizeof config);
	if (!lw_cheevos_init(host, &hooks))
		goto fail;
	if (lw_cheevos_user_agent(agent, sizeof agent, "Wii") >= sizeof agent) {
		LW_LOGE(MOD, "User-Agent too long");
		lw_cheevos_deinit();
		goto fail;
	}
	config.user_agent = agent;
	LW_LOGI(MOD, "User-Agent: %s", agent);
	if (!lw_http_wii_start(&http, &config)) {
		lw_cheevos_deinit();
		goto fail;
	}
	started = true;
	lw_cheevos_attach_http(&http.queue);
	attach_loader();
	lw_cheevos_login_token(user, token); /* rc_client keeps its own copy */
	lw_cheevos_wipe(token, sizeof token);
	return true;
fail:
	lw_cheevos_wipe(token, sizeof token);
	LW_LOGW(MOD, "achievements off");
	return false;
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
	lw_http_wii_stop(&http, STOP_WAIT_MS);
	lw_cheevos_deinit(); /* answers what is left itself, not through the queue */
	if (loader_lock_made) /* the loader was joined by lw_cheevos_deinit */
		LWP_MutexDestroy(loader_mutex);
	loader_lock_made = false;
	started = false;
}
