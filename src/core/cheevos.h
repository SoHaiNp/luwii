/* RetroAchievements through rcheevos' rc_client: login, game identification,
 * the achievement checks every frame, unlocks. Platform independent: the
 * requests go through the HTTP queue (http_queue.h); the platform supplies
 * the queue, the stored login and whatever it shows on screen.
 *
 * Casual (softcore) only: hardcore stays off until RetroAchievements
 * approves this client.
 *
 * Main thread only. Order:
 *
 *   lw_cheevos_init(host, hooks)
 *   lw_cheevos_user_agent(...)           to start the HTTP queue with it
 *   lw_cheevos_attach_http(queue)
 *   lw_cheevos_login_token(user, token)  or lw_cheevos_login_password
 *   lw_cheevos_load_game(path, data, size), after lw_frontend_load
 *   every frame: lw_frontend_run_frame(); lw_cheevos_do_frame();
 *   between frames: lw_cheevos_poll()
 *   lw_cheevos_busy() to wait for pending requests (an unlock) before exit
 *   stop the HTTP worker (it delivers the cancelled answers), then
 *   lw_cheevos_deinit()
 *
 * Secrets: the password is used once and never kept; the token is handed
 * to the platform (hooks.save_token) and never logged.
 */
#ifndef LUWII_CORE_CHEEVOS_H
#define LUWII_CORE_CHEEVOS_H

#include <stdbool.h>
#include <stddef.h>

#include "core/http_queue.h"

#define LW_CHEEVOS_DEFAULT_HOST "http://retroachievements.org"

enum lw_cheevos_note {
	LW_CHEEVOS_NOTE_INFO,    /* logged in, game recognised */
	LW_CHEEVOS_NOTE_UNLOCK,  /* an achievement was earned */
	LW_CHEEVOS_NOTE_PROBLEM  /* login failed, offline, unknown game */
};

enum lw_cheevos_state {
	LW_CHEEVOS_OFF,
	LW_CHEEVOS_LOGGING_IN,
	LW_CHEEVOS_LOGGED_IN,  /* no game yet */
	LW_CHEEVOS_LOADING,
	LW_CHEEVOS_ACTIVE,     /* game identified, achievements being checked */
	LW_CHEEVOS_NO_GAME,    /* the game is not known to RetroAchievements */
	LW_CHEEVOS_FAILED      /* login or loading failed: achievements unavailable */
};

struct lw_cheevos_hooks {
	void *user;
	/* A short message for the player (later on screen; today the log).
	 * May be NULL. */
	void (*note)(void *user, enum lw_cheevos_note kind, const char *text);
	/* After a password login: the token to keep for the next logins. May
	 * be NULL. Never log it. */
	void (*save_token)(void *user, const char *username, const char *token);
};

/* host: NULL for LW_CHEEVOS_DEFAULT_HOST; "http://host[:port]" only. */
bool lw_cheevos_init(const char *host, const struct lw_cheevos_hooks *hooks);

/* "LuWii/<version> (<platform>) <core>/<version> rcheevos/<version>",
 * with spaces and other characters a User-Agent token cannot hold replaced.
 * After lw_frontend_init. Returns the length (snprintf-style). */
size_t lw_cheevos_user_agent(char *buf, size_t cap, const char *platform);

/* The queue every request goes through. It must outlive lw_cheevos_deinit
 * (stopped before it, so that its answers are delivered first). */
void lw_cheevos_attach_http(struct lw_http_queue *queue);

void lw_cheevos_login_token(const char *username, const char *token);
void lw_cheevos_login_password(const char *username, const char *password);

/* Identifies the loaded game (by hash) and loads its achievements. Waits
 * for the login if it is still running. */
void lw_cheevos_load_game(const char *path, const void *data, size_t size);

/* After each retro_run: checks the achievements. Allocates only when one
 * is earned (rc_client builds the request). */
void lw_cheevos_do_frame(void);

/* Between frames: delivers finished requests (and refused ones). */
void lw_cheevos_poll(void);
/* Instead of lw_cheevos_do_frame while no frame runs (paused, exiting):
 * runs rc_client's timers, such as the retry of a failed unlock. */
void lw_cheevos_idle(void);

enum lw_cheevos_state lw_cheevos_state(void);
/* true while a request is in the queue or waiting to be reported, or an
 * unlock failed and waits for its retry (offline). */
bool lw_cheevos_busy(void);

void lw_cheevos_deinit(void);

#endif
