/* fileno, mkdir, termios, nanosleep and friends are POSIX, not C99. */
#define _POSIX_C_SOURCE 200809L

#include "platform/common/ra_account.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "core/cheevos.h"
#include "core/cheevos_account.h"
#include "core/log.h"
#include "platform/common/http_posix.h"

#define MOD "ra"
#define USER_MAX LW_CHEEVOS_USER_MAX
#define TOKEN_MAX LW_CHEEVOS_TOKEN_MAX
#define SECRET_MAX 256

static struct lw_http_posix http;
static bool started;
/* The achievements' loader thread (core/cheevos.h). */
static pthread_mutex_t loader_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_t loader_thread;
static void (*loader_fn)(void *arg);
static void *loader_arg;
static char account_path[1024];
static bool token_saved;

static void sleep_ms(unsigned ms)
{
	struct timespec t;

	t.tv_sec = ms / 1000;
	t.tv_nsec = (long)(ms % 1000) * 1000000L;
	nanosleep(&t, NULL);
}

static uint32_t now_ms(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

/* Wipes a secret so it does not linger in memory. */
static void wipe(char *s, size_t n)
{
	lw_cheevos_wipe(s, n);
}

bool lw_ra_default_account_path(char *buf, size_t cap)
{
	const char *xdg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
	int n;

	if (xdg && *xdg)
		n = snprintf(buf, cap, "%s/luwii/" LW_CHEEVOS_ACCOUNT_FILE, xdg);
	else if (home && *home)
		n = snprintf(buf, cap, "%s/.config/luwii/" LW_CHEEVOS_ACCOUNT_FILE, home);
	else
		return false;
	return n > 0 && (size_t)n < cap;
}

static const char *path_or_default(const char *path)
{
	if (path)
		return path;
	if (!lw_ra_default_account_path(account_path, sizeof account_path))
		return NULL;
	return account_path;
}

bool lw_ra_read_account(const char *path, char *user, size_t user_cap, char *token,
                        size_t token_cap)
{
	char text[512];
	struct stat st;
	size_t len;
	FILE *f = fopen(path, "r");
	bool ok;

	if (!f) {
		if (errno == ENOENT)
			LW_LOGI(MOD, "no RetroAchievements account (%s): run with --ra-login USER first",
			        path);
		else
			LW_LOGW(MOD, "cannot read %s: %s", path, strerror(errno));
		return false;
	}
	if (fstat(fileno(f), &st) == 0 && (st.st_mode & 077))
		LW_LOGW(MOD, "%s can be read by other users: chmod 600 it", path);
	len = fread(text, 1, sizeof text - 1, f);
	fclose(f);
	text[len] = '\0';
	ok = lw_cheevos_parse_account(text, user, user_cap, token, token_cap);
	wipe(text, sizeof text);
	if (!ok)
		LW_LOGW(MOD, "%s: expected user= and token= lines", path);
	return ok;
}

/* mkdir -p of the folder holding path, private to the user. */
static bool make_parent(const char *path)
{
	char dir[1024];
	char *p;

	if (strlen(path) >= sizeof dir)
		return false;
	strcpy(dir, path);
	p = strrchr(dir, '/');
	if (!p || p == dir)
		return true;
	*p = '\0';
	for (p = dir + 1; *p; p++) {
		if (*p != '/')
			continue;
		*p = '\0';
		if (mkdir(dir, 0700) != 0 && errno != EEXIST)
			return false;
		*p = '/';
	}
	return mkdir(dir, 0700) == 0 || errno == EEXIST;
}

bool lw_ra_write_account(const char *path, const char *user, const char *token)
{
	char tmp[1100], text[LW_CHEEVOS_USER_MAX + LW_CHEEVOS_TOKEN_MAX + 128];
	size_t len = lw_cheevos_format_account(text, sizeof text, user, token);
	FILE *f;
	int fd;
	bool ok;

	if (!len || !make_parent(path) ||
	    snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) {
		LW_LOGE(MOD, "cannot create %s", path);
		lw_cheevos_wipe(text, sizeof text);
		return false;
	}
	unlink(tmp);
	/* Created 0600 from the start: the token is never readable by others,
	 * not even for a moment. */
	fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL, 0600);
	if (fd < 0 || !(f = fdopen(fd, "w"))) {
		LW_LOGE(MOD, "cannot write %s: %s", tmp, strerror(errno));
		if (fd >= 0)
			close(fd);
		lw_cheevos_wipe(text, sizeof text);
		return false;
	}
	ok = fwrite(text, 1, len, f) == len;
	lw_cheevos_wipe(text, sizeof text);
	ok = fflush(f) == 0 && fsync(fd) == 0 && ok;
	ok = fclose(f) == 0 && ok;
	if (!ok || rename(tmp, path) != 0) {
		LW_LOGE(MOD, "cannot write %s: %s", path, strerror(errno));
		unlink(tmp);
		return false;
	}
	return true;
}

/* A line from the terminal without echo, or from stdin if it is not one. */
/* The terminal as it was before the prompt, restored if Ctrl-C (or another
 * signal) ends the program while echo is off. */
static struct termios saved_tty;

static void restore_tty_and_die(int sig)
{
	tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved_tty);
	signal(sig, SIG_DFL);
	raise(sig);
}

static bool read_password(char *buf, size_t cap)
{
	static const int sigs[] = { SIGINT, SIGTERM, SIGHUP, SIGQUIT };
	struct termios quiet;
	void (*old_handlers[4])(int);
	bool tty = isatty(STDIN_FILENO) && tcgetattr(STDIN_FILENO, &saved_tty) == 0;
	bool whole;
	size_t i, n;

	if (tty) {
		fprintf(stderr, "RetroAchievements password (not shown, not stored): ");
		fflush(stderr);
		for (i = 0; i < 4; i++)
			old_handlers[i] = signal(sigs[i], restore_tty_and_die);
		quiet = saved_tty;
		quiet.c_lflag &= ~(tcflag_t)ECHO;
		tcsetattr(STDIN_FILENO, TCSAFLUSH, &quiet);
	}
	if (!fgets(buf, (int)cap, stdin))
		buf[0] = '\0';
	if (tty) {
		tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved_tty);
		for (i = 0; i < 4; i++)
			signal(sigs[i], old_handlers[i]);
		fprintf(stderr, "\n");
	}
	n = strcspn(buf, "\r\n");
	/* No line end and more to read: longer than the buffer. Refused rather
	 * than sent cut short (the server would only say it is wrong). */
	whole = buf[n] != '\0' || feof(stdin) || n + 1 < cap;
	buf[n] = '\0';
	if (!whole) {
		LW_LOGE(MOD, "password longer than %u characters", (unsigned)(cap - 2));
		return false;
	}
	return n > 0;
}

static void save_token(void *user, const char *username, const char *token)
{
	(void)user;
	if (lw_ra_write_account(account_path, username, token)) {
		token_saved = true;
		LW_LOGI(MOD, "token saved to %s (the password was not stored)", account_path);
	}
}

static void loader_lock(void *user)
{
	(void)user;
	pthread_mutex_lock(&loader_mutex);
}

static void loader_unlock(void *user)
{
	(void)user;
	pthread_mutex_unlock(&loader_mutex);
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
	return pthread_create(&loader_thread, NULL, loader_entry, NULL) == 0;
}

static void loader_join(void *user)
{
	(void)user;
	pthread_join(loader_thread, NULL);
}

static bool start_http(const char *platform)
{
	struct lw_http_config config;
	char agent[LW_HTTP_QUEUE_AGENT_MAX];

	memset(&config, 0, sizeof config);
	if (lw_cheevos_user_agent(agent, sizeof agent, platform) >= sizeof agent) {
		LW_LOGE(MOD, "User-Agent too long");
		return false;
	}
	LW_LOGI(MOD, "User-Agent: %s", agent);
	config.user_agent = agent;
	if (!lw_http_posix_start(&http, &config))
		return false;
	lw_cheevos_attach_http(&http.queue);
	started = true;
	return true;
}

static bool waiting(void)
{
	enum lw_cheevos_state s = lw_cheevos_state();

	return s == LW_CHEEVOS_LOGGING_IN || s == LW_CHEEVOS_LOADING;
}

static void wait_while(bool (*cond)(void), unsigned timeout_ms)
{
	uint32_t start = now_ms();

	for (;;) {
		lw_cheevos_poll();
		lw_cheevos_idle(); /* retries of failed unlocks run from here */
		if (!cond() || (uint32_t)(now_ms() - start) >= timeout_ms)
			break;
		sleep_ms(10);
	}
}

int lw_ra_login_command(const char *user, const struct lw_ra_options *opts, const char *platform)
{
	char password[SECRET_MAX];
	struct lw_cheevos_hooks hooks;
	const char *path = path_or_default(opts->account);
	int status = 1;

	if (!path) {
		LW_LOGE(MOD, "no place for the account file (HOME is not set): use --ra-account");
		return 2;
	}
	if (path != account_path)
		snprintf(account_path, sizeof account_path, "%s", path);
	if (!read_password(password, sizeof password)) {
		LW_LOGE(MOD, "no password given");
		return 2;
	}
	memset(&hooks, 0, sizeof hooks);
	hooks.save_token = save_token;
	if (lw_cheevos_init(opts->host, &hooks) && start_http(platform)) {
		lw_cheevos_login_password(user, password);
		wipe(password, sizeof password);
		wait_while(waiting, 30000);
		status = token_saved ? 0 : 1;
	}
	wipe(password, sizeof password);
	lw_ra_stop(0);
	return status;
}

bool lw_ra_start(const struct lw_ra_options *opts, const char *platform)
{
	char user[USER_MAX], token[TOKEN_MAX];
	const char *path = path_or_default(opts->account);
	struct lw_cheevos_hooks hooks;
	const struct lw_cheevos_threads threads = { NULL, loader_lock, loader_unlock, loader_start,
	                                            loader_join };

	if (!path) {
		LW_LOGW(MOD, "no account file (HOME is not set): achievements off");
		return false;
	}
	if (!lw_ra_read_account(path, user, sizeof user, token, sizeof token))
		return false;
	memset(&hooks, 0, sizeof hooks);
	hooks.note = opts->note;
	hooks.user = opts->note_user;
	if (!lw_cheevos_init(opts->host, &hooks) || !start_http(platform)) {
		wipe(token, sizeof token);
		lw_ra_stop(0);
		return false;
	}
	/* After start_http: it installs the log lock the loader needs. */
	lw_cheevos_attach_threads(&threads);
	lw_cheevos_login_token(user, token); /* rc_client keeps its own copy */
	wipe(token, sizeof token);
	return true;
}

void lw_ra_wait_ready(unsigned timeout_ms)
{
	wait_while(waiting, timeout_ms);
}

static bool waiting_or_retrying(void)
{
	return waiting() || lw_cheevos_retrying();
}

void lw_ra_wait_retries(unsigned timeout_ms)
{
	wait_while(waiting_or_retrying, timeout_ms);
}

void lw_ra_stop(unsigned flush_ms)
{
	if (started) {
		wait_while(lw_cheevos_busy, flush_ms);
		if (lw_cheevos_busy())
			LW_LOGW(MOD, "leaving with requests unfinished");
		lw_http_posix_stop(&http); /* delivers the cancelled answers */
		started = false;
	}
	lw_cheevos_deinit();
}
