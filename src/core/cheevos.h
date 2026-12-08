/* RetroAchievements through rcheevos' rc_client: login, game identification,
 * the achievement checks every frame, unlocks. Platform independent: the
 * requests go through the HTTP queue (http_queue.h); the platform supplies
 * the queue, the stored login and whatever it shows on screen.
 *
 * Casual (softcore) only: hardcore stays off until RetroAchievements
 * approves this client.
 *
 * Main thread only (the loader thread below is this module's own). Order:
 *
 *   lw_cheevos_init(host, hooks)
 *   lw_cheevos_user_agent(...)           to start the HTTP queue with it
 *   lw_cheevos_attach_http(queue)
 *   lw_cheevos_attach_threads(threads)   optional, see below
 *   lw_cheevos_login_token(user, token)  or lw_cheevos_login_password, or
 *                                        neither (no account yet: a
 *                                        password login later, #80)
 *   lw_cheevos_load_game(path, data, size), after lw_frontend_load
 *   lw_cheevos_unload_game() before lw_frontend_unload (rc_client reads
 *   the core's memory), then the next game's lw_cheevos_load_game; the
 *   login stays
 *   every frame: lw_frontend_run_frame(); lw_cheevos_do_frame();
 *   between frames: lw_cheevos_poll()
 *   lw_cheevos_busy() to wait for pending requests (an unlock) before exit
 *   stop the HTTP worker (it delivers the cancelled answers), then
 *   lw_cheevos_deinit()
 *
 * The loader thread (#87): building a game's achievement set from the
 * server's answer (every achievement, leaderboard and the rich presence
 * script parsed into rc_client's runtime) takes ~0.5 s on the Wii for a big
 * set. With threads attached, that answer (if 4 KB or more) is handed to a
 * thread of its own, below the game's priority, and only the short final
 * step (the addresses checked, the set made live) runs on the main thread,
 * from lw_cheevos_do_frame or lw_cheevos_idle. Meanwhile, requests rc_client
 * asks for and the load's result wait for lw_cheevos_poll on the main
 * thread. Without threads, the set is built on the main thread, in
 * lw_cheevos_poll, as before.
 *
 * Secrets: never logged. The password goes to the server once (plain
 * HTTP: see docs/running.md) and is not kept by this module, though copies may stay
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
	LW_CHEEVOS_OFF,        /* not started */
	LW_CHEEVOS_LOGGED_OUT, /* started without an account, or logged out */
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

/* What the platform supplies for the loader thread. */
struct lw_cheevos_threads {
	void *user;
	/* A lock for what the main thread and the loader share; never nested,
	 * held only for a moment. */
	void (*lock)(void *user);
	void (*unlock)(void *user);
	/* Runs fn(arg) on a new thread, below the main thread and the threads
	 * that write to the card in priority (it only gets the time they leave
	 * idle). false if the thread cannot be made: the set is then built on
	 * the main thread. One thread at a time: join comes before the next. */
	bool (*start)(void *user, void (*fn)(void *arg), void *arg);
	/* Waits for that thread to return. */
	void (*join)(void *user);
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

/* After lw_cheevos_init, before lw_cheevos_load_game: builds the sets on a
 * thread of their own. Logging from it needs lw_log_set_lock first: without
 * a log lock, the set is still built on the main thread. t is copied. */
void lw_cheevos_attach_threads(const struct lw_cheevos_threads *t);

/* Tests: the loader thread works ms more (a busy wait, as a bigger set
 * would) before building the set. */
void lw_cheevos_test_slow_set(unsigned ms);
/* Tests (--test-retry-ms): the first pause before a retry after no answer
 * (below) is ms, not 60 s (login) or 15 s (game's set). Before init. */
void lw_cheevos_test_retry(unsigned ms);

/* Retries (#92): a token login that gets no answer (the server not
 * reached, the network down, the answer cut) is tried again from
 * lw_cheevos_poll for the whole session, 60 s after the failure, the pause
 * doubling up to 5 min, each retry logged once (info); this module keeps a
 * copy of the token meanwhile, wiped once logged in or given up. A token
 * the server refuses is not retried, nor a password login (not kept: who
 * typed it sees the error). A password login ends the token's retries.
 * A login or set answered with a 5xx status counts as no answer, as does a
 * cut connection; a 4xx or a JSON refusal does not. Answers cancelled by
 * the exit are not retried.
 * Once logged in, a game waiting for the login loads as if it had just
 * started. A game's set that gets no answer is loaded again up to 3 times,
 * 15, 30 and 60 s after each failure. */
void lw_cheevos_login_token(const char *username, const char *token);
/* false (logged), nothing sent, while a login is under way (a background
 * retry of the stored token): the caller says "wait" and keeps the text. */
bool lw_cheevos_login_password(const char *username, const char *password);
/* While held (the Wii's keyboard is open, its own login to come), the
 * stored login's retries wait; released, one that is due goes. Retries
 * also wait while achievements are off, and go when they are turned on. */
void lw_cheevos_hold_retries(bool hold);

/* Identifies the loaded game (by hash) and loads its achievements. Waits
 * for the login if it is still running. Without a login (none yet, or it
 * failed) or while achievements are off, the game is remembered and loaded
 * as soon as a login succeeds or they are turned on (the achievements count
 * from then on). data must stay valid until lw_cheevos_unload_game: the
 * hash is read from it, maybe later. */
void lw_cheevos_load_game(const char *path, const void *data, size_t size);
/* The game is going (the HOME menu's Quit game): waits for the loader
 * thread if it is building its set (it cannot be interrupted), then
 * rc_client forgets the game; its unlocks still in flight are delivered.
 * The state goes back to the login's. Before lw_frontend_unload. */
void lw_cheevos_unload_game(void);

/* Achievements on or off (the Achievements screen, #80), while running:
 * off unloads the game's achievements (unlocks in flight are still
 * delivered) and keeps the login; on loads them again. On by default. */
void lw_cheevos_set_enabled(bool on);

/* Log out (#80): the game's achievements unloaded, rc_client forgets the
 * user; the state becomes LOGGED_OUT. The platform deletes the stored
 * token itself. */
void lw_cheevos_logout(void);
/* The game was reset (lw_frontend_reset): the achievements' conditions
 * start over, as the game does. */
void lw_cheevos_reset(void);

/* Why the last login failed. */
enum lw_cheevos_login_error {
	LW_CHEEVOS_LOGIN_OK,
	LW_CHEEVOS_LOGIN_CREDENTIALS, /* wrong user or password, or the token refused */
	LW_CHEEVOS_LOGIN_NO_ANSWER,   /* the server was not reached (or the network is down) */
	LW_CHEEVOS_LOGIN_OTHER        /* anything else the server said */
};

/* For the HOME menu. */
struct lw_cheevos_summary {
	enum lw_cheevos_state state;
	enum lw_cheevos_login_error login_error; /* when the login FAILED */
	bool logged_in;
	bool logging_in;          /* a login under way (state may say LOADING meanwhile) */
	bool login_retrying;      /* the stored login got no answer: tried again (#92), even
	                             while that retry is under way (logging_in then) */
	bool enabled;
	char user[64];            /* display name, "" before the login */
	unsigned points;          /* the user's (casual) */
	unsigned unlocked, total; /* the game's, when ACTIVE */
};
void lw_cheevos_summary(struct lw_cheevos_summary *out);

/* Hardcore is on (never yet: casual only until RetroAchievements approves
 * LuWii). A save state may not be loaded in hardcore (#103). */
bool lw_cheevos_hardcore(void);
/* Save states (#103): the achievements' progress (hit counts, measured
 * values...) for the state's ACHV block. 0 while no game's set is loaded
 * (not logged in, unknown game, still loading, achievements off).
 * progress_save: false (logged) if it could not. progress_load: the
 * progress of a loaded state, or NULL for a state without one (the
 * achievements start over, as RetroArch does); a block that cannot be
 * read starts them over too (logged). Nothing without a loaded set. */
size_t lw_cheevos_progress_size(void);
bool lw_cheevos_progress_save(void *data, size_t size);
void lw_cheevos_progress_load(const void *data, size_t size);
/* A login under way given up (the keyboard's HOME): logged out, its answer
 * ignored. Nothing if no login is under way. */
void lw_cheevos_cancel_login(void);

/* After each retro_run: checks the achievements, then runs rc_client's
 * timers (rc_client_idle). Usually only memory reads and comparisons, but
 * it allocates and logs when an achievement is earned, when a failed
 * unlock is retried and for the presence ping every ~2 minutes (rc_client
 * builds those requests), and once per game it makes the built set live
 * (its addresses checked against the core's memory); the requests
 * themselves never wait here. */
void lw_cheevos_do_frame(void);

/* Between frames: delivers finished requests (and refused ones) and
 * submits those that waited for room in the HTTP queue. */
void lw_cheevos_poll(void);
/* Instead of lw_cheevos_do_frame while no frame runs (paused, exiting):
 * runs rc_client's timers, such as the retry of a failed unlock. */
void lw_cheevos_idle(void);

enum lw_cheevos_state lw_cheevos_state(void);
/* A login or the game's set waits for its retry after no answer. */
bool lw_cheevos_retrying(void);
/* true while a request is in the queue or waiting to be reported, or an
 * unlock failed and waits for its retry (offline): the network is in use.
 * Not the loader thread: for the "network busy" marks of the logs. */
bool lw_cheevos_network_busy(void);
/* true while a request is in the queue or waiting to be reported, an
 * unlock failed and waits for its retry (offline), or the loader thread is
 * building a set (deinit would wait for it). */
bool lw_cheevos_busy(void);

/* Waits for the loader thread first, if it is still building a set (it
 * cannot be interrupted: no time limit; ~0.5 s of CPU on the Wii for a big
 * set, longer only with lw_cheevos_test_slow_set). */
void lw_cheevos_deinit(void);

#endif
