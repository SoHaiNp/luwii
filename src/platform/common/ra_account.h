/* RetroAchievements on the PC programs: the stored login, the one-time
 * password prompt and the HTTP worker. The achievement logic itself is
 * shared with the Wii (src/core/cheevos.h).
 *
 * The account file holds the username and the token, never the password:
 *
 *   user=LuWiiDev
 *   token=...
 *
 * Default place: $XDG_CONFIG_HOME/luwii/retroachievements.cfg (or
 * ~/.config/luwii/...), written with mode 0600. */
#ifndef LUWII_PLATFORM_COMMON_RA_ACCOUNT_H
#define LUWII_PLATFORM_COMMON_RA_ACCOUNT_H

#include <stdbool.h>
#include <stddef.h>

#include "core/cheevos.h"

struct lw_ra_options {
	bool enabled;
	const char *host;    /* NULL: http://retroachievements.org */
	const char *account; /* NULL: the default account file */
	/* Messages for the player (unlocks, the login result, problems), as
	 * in struct lw_cheevos_hooks; may be NULL. They are logged anyway. */
	void (*note)(void *user, const struct lw_cheevos_message *msg);
	void *note_user;
};

#define LW_RA_CLI_HELP \
	"  --ra-login USER     log in to RetroAchievements once: asks for the password\n" \
	"                      (never stored) and saves a token, then exits\n" \
	"  --ra-account FILE   account file (default ~/.config/luwii/retroachievements.cfg)\n" \
	"  --ra-host URL       server, http:// only (default http://retroachievements.org)\n"

/* Logs in with a password read from the terminal (without echo; or from
 * stdin when it is not a terminal) and saves the token. Returns the exit
 * status for main. After lw_frontend_init (the User-Agent names the core). */
int lw_ra_login_command(const char *user, const struct lw_ra_options *opts, const char *platform);

/* Starts the HTTP worker and logs in with the stored token. false (and a
 * log line) if there is no account file or it is unreadable: the program
 * runs without achievements. After lw_frontend_init. */
bool lw_ra_start(const struct lw_ra_options *opts, const char *platform);

/* Polls until login and game loading have finished, up to timeout_ms (for
 * the headless runner, which would otherwise finish first). */
void lw_ra_wait_ready(unsigned timeout_ms);
/* Tests (--test-retry-ms): as lw_ra_wait_ready, also through the retries
 * of a login or a game's set that got no answer (#92). */
void lw_ra_wait_retries(unsigned timeout_ms);

/* Waits up to flush_ms for requests in flight (an unlock just earned), then
 * stops the worker and rc_client. Safe to call if never started. */
void lw_ra_stop(unsigned flush_ms);

/* For tests and the login command. */
bool lw_ra_default_account_path(char *buf, size_t cap);
bool lw_ra_read_account(const char *path, char *user, size_t user_cap, char *token,
                        size_t token_cap);
bool lw_ra_write_account(const char *path, const char *user, const char *token);

#endif
