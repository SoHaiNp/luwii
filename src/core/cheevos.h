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
 *   (one game per session for now: there is no unload yet, so deinit
 *   before lw_frontend_unload, as rc_client reads the core's memory)
 *   every frame: lw_frontend_run_frame(); lw_cheevos_do_frame();
 *   between frames: lw_cheevos_poll()
 *   lw_cheevos_busy() to wait for pending requests (an unlock) before exit
 *   stop the HTTP worker (it delivers the cancelled answers), then
 *   lw_cheevos_deinit()
 *
 * Secrets: never logged. The password goes to the server once (plain
 * HTTP: see README) and is not kept by this module, though copies may stay
 * in freed memory until the process exits (rc_client's request, the HTTP
 * queue's slot); the login command exits right after. The token is handed
 * to the platform (hooks.save_token).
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

struct lw_cheevos_message {
	enum lw_cheevos_note kind;
	const char *text;  /* the whole message, as logged: "Unlocked: X (5 points)" */
	const char *screen; /* a short form for the screen (fits the popup), or NULL */
	const char *title;  /* an unlock: the achievement's title; otherwise NULL */
	unsigned points;    /* an unlock: its points */
};

struct lw_cheevos_hooks {
	void *user;
	/* A short message for the player, also logged; lw_osd_push_cheevos
	 * shows it on screen. msg and its strings are valid during the call
	 * only (copy what is kept). May be NULL. */
	void (*note)(void *user, const struct lw_cheevos_message *msg);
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
 * for the login if it is still running. data must stay valid until the
 * loading ends (state no longer LOADING): the hash is read from it. */
void lw_cheevos_load_game(const char *path, const void *data, size_t size);

/* After each retro_run: checks the achievements, then runs rc_client's
 * timers (rc_client_idle). Usually only memory reads and comparisons, but
 * it allocates and logs when an achievement is earned, when a failed
 * unlock is retried and for the presence ping every ~2 minutes (rc_client
 * builds those requests); the requests themselves never wait here. */
void lw_cheevos_do_frame(void);

/* Between frames: delivers finished requests (and refused ones) and
 * submits those that waited for room in the HTTP queue. */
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
