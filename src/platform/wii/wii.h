/* Wii backend (libogc): shared declarations between its files. */
#ifndef LUWII_PLATFORM_WII_H
#define LUWII_PLATFORM_WII_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <gctypes.h>

#include "core/battery.h"
#include "core/list_look.h"
#include "core/cheevos.h"
#include "core/frontend.h"
#include "core/log.h"
#include "core/menu.h"
#include "core/pace.h"
#include "core/savestate.h"

/* ---- video.c ---------------------------------------------------------- */

struct _gx_rmodeobj;

/* The video interface (VI) in the console's preferred mode (480i, 480p or
 * PAL, as set in the Wii's settings) and two framebuffers, black. First
 * thing at boot, so that an error can be shown on screen (lw_wii_video_text). */
bool lw_wii_video_init(void);
/* The mode and a framebuffer of it (the one shown first), for the crash
 * screen (crash.c); NULL before lw_wii_video_init or if it failed. */
struct _gx_rmodeobj *lw_wii_video_mode(void);
void *lw_wii_video_xfb(void);
/* The display's refresh rate: 50 Hz (PAL) or 59.94 Hz (all the others). */
double lw_wii_video_refresh_hz(void);
/* "640x480 interlaced, NTSC" and the like, for the log. */
const char *lw_wii_video_mode_name(void);
/* The GPU (GX) and the texture for the core's largest frame; the buffers
 * for notes, the health panel and a whole screen (the HOME menu), once:
 * nothing is allocated while the game runs. Again for each game, after
 * lw_wii_video_end_game. */
bool lw_wii_video_start(const struct lw_av_info *av, enum lw_pixel_format format);
/* The game is gone: its texture freed, no game picture drawn (the game
 * list's screen shows again). */
void lw_wii_video_end_game(void);
/* lw_platform.video: converts the frame into the texture (4x4 tiles). */
void lw_wii_video_frame(void *user, const void *pixels, unsigned width, unsigned height,
                        size_t pitch, enum lw_pixel_format format);
/* Before lw_wii_video_draw, every refresh: moves core/osd's clock and, when
 * the note changed, draws it into its texture (then true). */
bool lw_wii_video_osd(uint32_t now_ms);
/* Draws the last frame (whole multiples of its size, centred, black bars)
 * and the note and the health panel on screen, if any, into the GPU's framebuffer, and waits for
 * the GPU. */
void lw_wii_video_draw(void);
/* The health overlay (core/health.h): draws these lines into its panel,
 * shown by every lw_wii_video_draw until hidden. Before lw_wii_video_draw,
 * like lw_wii_video_osd. false if it cannot show (no memory for it at
 * start, logged then; no video; a screen too small). */
bool lw_wii_video_panel(const char *const *lines, unsigned n);
void lw_wii_video_panel_hide(void);
/* The EFB's size, the screen given to core/osd and core/game_list (0 x 0
 * without a video mode). */
void lw_wii_video_size(int *w, int *h);
/* A whole screen: pixels, the EFB's size in ARGB8888 values, shown by
 * every lw_wii_video_draw until lw_wii_video_screen_end: the game list
 * (starts the GPU if lw_wii_video_start has not), or the HOME menu over
 * the game's last picture (its alpha blending the two). Again for each
 * change. false if it cannot show (no memory: only before the first game). */
bool lw_wii_video_screen(const uint32_t *pixels);
void lw_wii_video_screen_end(void);
/* A cover under the game list's screen (#16): its texture (a GXTexObj),
 * its picture's size in it, and where it goes, in screen pixels. */
struct lw_wii_video_cover {
	void *obj;
	unsigned pic_w, pic_h, tex_w, tex_h;
	int x, y, w, h;
};
/* The covers lw_wii_video_draw draws before the screen (whose alpha 0
 * shows them, core/game_list.h), until the next call or
 * lw_wii_video_screen_end: at most LW_WII_VIDEO_COVERS, copied. */
#define LW_WII_VIDEO_COVERS 18
void lw_wii_video_covers(const struct lw_wii_video_cover *covers, size_t n);
/* Writes what lw_wii_video_draw left in the GPU's framebuffer (EFB) as a
 * PPM (for tests); call between draw and show. */
bool lw_wii_video_screenshot(const char *path);
/* After lw_wii_video_show: what the TV got (the XFB, back to RGB). */
bool lw_wii_video_screenshot_tv(const char *path);
/* Copies the picture to the TV's framebuffer and waits for the next
 * vertical blank. Returns how many blanks passed since the last call (1
 * when on time). */
unsigned lw_wii_video_show(void);
/* lw_wii_video_show in two steps, for the main loop to time them: the copy
 * (shown from the next blank), then the wait. lw_wii_video_wait alone (no
 * copy) waits for a blank and restarts the count from it. */
void lw_wii_video_copy(void);
unsigned lw_wii_video_wait(void);
/* How the picture is drawn when its width is not a whole multiple of the
 * frame's (#106; see video.c): "nearest" (the default: columns of uneven
 * width), "linear" (a horizontal filter) or "sharp" (a whole multiple
 * first, then the filter for the rest). Until the settings screen (#36),
 * through --test-scaler; call before lw_wii_video_start. False for another
 * name. */
bool lw_wii_video_set_scaler(const char *name);
/* Shows text on the screen (libogc's console), for an error the player
 * must see; printf then writes there. GX stays as it is (idle: every pass
 * ends with GX_DrawDone), so the list or a game can draw again after it
 * without starting the GPU a second time. */
void lw_wii_video_text(void);

/* ---- crash.c ------------------------------------------------------------ */

/* Crash reports (#39): our handler of the CPU's exceptions in place of
 * libogc's red screen. Call once the log is open, from the main thread:
 * logs (a warning) a report an earlier run left and nobody has seen
 * (luwii/crash/noticed.dat), and readies luwii/crash/<n>.txt for this one.
 * no_one_watching (--frames, --bench): after a crash, back to the loader
 * once the report is written, without waiting for a button. */
void lw_wii_crash_install(const char *base, bool no_one_watching);
/* Names a thread for the report ("network"); again for a thread made
 * anew under the same name. The installing thread is "main". */
void lw_wii_crash_thread(uint32_t thread, const char *name);
/* The core of the game running ("" or NULL: none); the string must last. */
void lw_wii_crash_set_core(const char *name);
/* --test-crash: writes to address 0 (the planted crash of the tests). */
void lw_wii_crash_test(void);
/* --test-crash-shot: after the report, the TV's framebuffer as the crash
 * screen left it goes to path, as it is (YUY2), after a line
 * "LUWII-YUY2 <width> <height>". The string must last. */
void lw_wii_crash_set_shot(const char *path);

/* ---- build_id.c (made by the Makefile) --------------------------------- */

/* The commit this program was built from (git describe: "6cc438a400b2", with
 * "-dirty" for uncommitted changes; "unknown" outside git), for --bench's
 * reports. In a file of its own, so that a new commit rebuilds only it. */
extern const char lw_build_id[];

/* ---- audio.c ---------------------------------------------------------- */

/* The DSP mixer (AESND) with one stereo voice fed from a ring buffer. Plays
 * once the buffer holds its target (about 60 ms). */
bool lw_wii_audio_open(double core_rate);
/* lw_platform.audio. */
size_t lw_wii_audio_push(void *user, const int16_t *frames, size_t count);
/* Once per refresh: starts playback when the buffer is full enough, and sets
 * the playback rate (core/pace.h). */
void lw_wii_audio_update(const struct lw_pace *pace);
/* The game paused (the HOME menu): silence at once. lw_wii_audio_update
 * starts again once the game has refilled the buffer. */
void lw_wii_audio_pause(void);
/* Logs the statistics (played, dropped and missing audio) and stops; a
 * second call does nothing. Again lw_wii_audio_open for the next game. */
void lw_wii_audio_close(void);

/* ---- input.c ---------------------------------------------------------- */

/* clock: the log's (for the times in the controller's lines). */
void lw_wii_input_init(lw_clock_ms_fn clock);
/* lw_platform.input_poll and input_state: player 1 is the first Wii Remote
 * (held sideways), its Classic Controller and the first GameCube
 * controller, all at once. */
void lw_wii_input_poll(void *user);
int16_t lw_wii_input_state(void *user, unsigned port, unsigned device, unsigned index,
                           unsigned id);
/* HOME on the Wii Remote or the Classic, or Start + Z held for a second on
 * the GameCube controller (seen by the last poll): held now. */
bool lw_wii_input_home(void);
/* Which ("HOME on Wii Remote 1", ...), or NULL. */
const char *lw_wii_input_home_reason(void);
/* The buttons held at the last poll as core/nav.h's: directions (D-pad or
 * a stick), A (PICK), B (BACK), HOME, + (PLUS), - (MINUS): core/nav.h. */
unsigned lw_wii_input_nav(void);
/* When the HOME menu closes: the buttons held now (the A that chose
 * Resume) are not the game's until released. */
void lw_wii_input_mask_held(void);
/* Tests (--test-menu, and the word "home" of --test-list and --test-menu):
 * HOME held for the next polls polls, as if pressed. */
void lw_wii_input_test_home(unsigned polls);
/* At exit: a log line per controller of player 1 that was used, with its
 * presses (sticks count as D-pad presses), or "no controller was used";
 * then Wii Remote 1's dropouts (core/dropout.h) and battery. */
void lw_wii_input_report(void);
/* The health overlay's buttons were held for a second (see input.c): what
 * was held ("L + R on the Classic Controller"), once; NULL otherwise. */
const char *lw_wii_input_overlay_toggle(void);
/* Wii Remote 1's last status round trip in ms, or -1 if none yet. */
long lw_wii_input_link_ms(void);
/* Whether the network is busy now, for the dropout lines (set each pass). */
void lw_wii_input_set_network_busy(bool busy);
/* The Wii Remote's power button (libogc's power callback no longer runs
 * once input.c has its disconnect callback). */
void lw_wii_input_set_remote_power(void (*cb)(s32 chan));
/* --test-pad-dropout: Wii Remote 1 unreadable for polls polls, once, soon
 * after it is connected. */
void lw_wii_input_test_dropout(unsigned polls);
/* --test-pad-disconnect: the Wii closes Wii Remote 1's link, once, a few
 * seconds after it is connected (a real disconnection, logged with its
 * reason, and no dropout). */
void lw_wii_input_test_disconnect(void);

/* ---- save_writer.c ---------------------------------------------------- */

/* The writer's slots: the battery save's kinds, then a save state's picture
 * and the state (#103). The lowest pending slot is written first, so an old
 * picture is deleted before its slot's new state is written. */
#define LW_WII_SAVE_PICTURE LW_BATTERY_KINDS
#define LW_WII_SAVE_STATE (LW_BATTERY_KINDS + 1)
#define LW_WII_SAVE_SLOTS (LW_BATTERY_KINDS + 2)

/* The battery save's writer (core/battery.h): a buffer of sizes[k] bytes
 * for each kind of save, and the thread (unless thread is false: the
 * --test-save-no-thread negative control). false (logged) without the
 * thread: the writes then happen on the main thread. */
bool lw_wii_save_writer_start(const size_t sizes[LW_BATTERY_KINDS], bool thread);
/* struct lw_battery_io's write and failures. slot: one of the slots above;
 * data NULL: path is deleted instead (not there: fine). The slots past the
 * battery's get their buffer at their first write. */
bool lw_wii_save_write(void *user, unsigned slot, const char *path, const void *data,
                       size_t size);
unsigned lw_wii_save_failures(void *user);
/* No write waiting or going on. */
bool lw_wii_save_writer_idle(void);
/* That slot's write is over; the failures of that slot so far. */
bool lw_wii_save_slot_idle(unsigned slot);
unsigned lw_wii_save_slot_failures(unsigned slot);
/* Ends the writer, once idle. false if a write is still going (stuck in the
 * card): the thread is left to it. */
bool lw_wii_save_writer_stop(void);
/* Time spent writing saves to the card since the last call (core/missed.h's
 * "card writes"). */
uint32_t lw_wii_save_take_card_us(void);
/* --test-slow-card: each save write takes ms longer. */
void lw_wii_save_test_slow(unsigned ms);

/* ---- ra.c ------------------------------------------------------------- */

/* RetroAchievements: with the account file base/retroachievements.cfg
 * (see ra.c), starts the network worker and logs in with its token;
 * without it, achievements wait for a login from the HOME menu (#80), and
 * the network waits for it too. host: NULL
 * for retroachievements.org. false (logged) if anything fails: the game
 * runs without achievements. */
bool lw_wii_ra_start(const char *base, const char *host);
bool lw_wii_ra_started(void);
/* The network worker was started (with an account, or for a login). */
bool lw_wii_ra_network_started(void);
/* A login with the password (the keyboard, #80), the network started for
 * it if it was not: the token is saved to the account file when it
 * succeeds (lw_wii_ra_token_saved). The password is not kept: wipe it
 * after the call. false if not started (or the network worker cannot). */
bool lw_wii_ra_login(const char *user, const char *password);
bool lw_wii_ra_token_saved(void);
/* Log out: the account file deleted. false if it could not be (logged). */
bool lw_wii_ra_logout(void);
/* After a game's achievements were asked for: with achievements on and
 * nobody logged in, a popup saying so (Luiz, 07-12-2026). */
void lw_wii_ra_game_started(void);
/* After a game loaded, before its achievements are asked for: the
 * User-Agent names the game's core (one program holds several, #115:
 * "LuWii/0.2.0 (Wii) fceumm_libretro/..."), from the next request on. */
void lw_wii_ra_follow_core(void);
/* The last account's user name ("" for none), kept after a log out. */
const char *lw_wii_ra_last_user(void);
/* The network is up. */
bool lw_wii_ra_online(void);
/* Waits up to flush_ms for requests in flight (an unlock just earned),
 * then stops the worker and the achievements. Nothing if not started. */
void lw_wii_ra_stop(unsigned flush_ms);
/* --test-set-inline: no loader thread, the game's achievement set is built
 * on the game's thread (the negative control of #87). Before start. */
void lw_wii_ra_test_inline(void);

/* ---- settings.c ------------------------------------------------------- */

struct lw_settings;
/* base/settings.cfg over the defaults (core/settings.h); none: the defaults. */
void lw_wii_settings_load(const char *base, struct lw_settings *s);
/* false (logged) if it could not be written. */
bool lw_wii_settings_save(const char *base, const struct lw_settings *s);

/* ---- list.c ----------------------------------------------------------- */

/* A console of the program (#115): one of its cores (core/cores.h). */
struct lw_wii_console {
	const char *system;     /* "gb" (CORE_SYSTEM): base/last-game/<system>.dat */
	const char *name;       /* "Game Boy" (CORE_CONSOLE) */
	const char *subtitle;   /* "Game Boy and Game Boy Color" (CORE_CONSOLE_SUBTITLE) */
	const char *extensions; /* its core's: "gb|gbc|dmg" */
	/* Its games' folder (#113): base/roms/<system>, or roms.<system> of
	 * settings.cfg (folder_set); shown: as the player reads it on the
	 * screen ("luwii/roms/gb", or the setting's path). base/roms is read
	 * after it, for every console. */
	const char *folder;
	const char *shown;
	bool folder_set;
	/* Its core's id ("gambatte"), and whether that core takes v0.1.0's
	 * saves from base/saves (#109): where a game's battery save and save
	 * states are, for its details (#16). */
	const char *core_id;
	bool adopts_old_saves;
};

enum lw_wii_list {
	LW_WII_LIST_PICKED,
	LW_WII_LIST_EMPTY,  /* no game in base/roms (or no folder) */
	LW_WII_LIST_BACK,   /* HOME (or Start + Z held on the GameCube controller) */
	LW_WII_LIST_QUIT,   /* Reset or Power */
	LW_WII_LIST_FAILED  /* logged */
};

/* The consoles screen (#115, core/console_list.h): a card for each of the
 * n consoles with its number of games in its folder and base/roms (all:
 * every console's extensions together; list.c says how), starting on
 * *console (lw_wii_last_console's, or the one whose list HOME left; one
 * without games is passed over), until one with games is picked (A; 2 on
 * the sideways Wii Remote: *console receives it), the way out (HOME:
 * BACK), or stop() (the console's Reset or Power: QUIT). A folder set in
 * settings.cfg that cannot be read is said on its console's card (#113).
 * EMPTY if no console has a game, and none such a problem. HOME counts only once
 * it has been up during this showing. After lw_wii_video_init; the screen
 * is gone when it returns.
 *
 * test_keys (--test-consoles, else NULL) and test_shot as the game
 * list's. */
enum lw_wii_list lw_wii_consoles(const char *base, const struct lw_wii_console *consoles, size_t n,
                                 const char *all, size_t *console, bool (*stop)(void),
                                 const char *test_keys, const char *test_shot);
/* The console of the last game picked in a list (base/last-console.dat),
 * or 0. */
size_t lw_wii_last_console(const char *base, const struct lw_wii_console *consoles, size_t n);

/* The game list (#78, core/game_list.h) of console (of n): the games in
 * its folder and in base/roms its core plays (files with one of its
 * extensions, or a .zip holding one; list.c says how) on the screen, starting on the last one picked for it,
 * until one is picked (A; 2 on the sideways Wii Remote), the way out
 * (HOME, or Start + Z held on the GameCube controller: BACK), or stop()
 * (the console's Reset or Power: QUIT). With more than one console, the
 * title names it and HOME goes back to the consoles (the caller's). On a
 * pick, rom receives its path; base/last-game/<system>.dat and
 * base/last-console.dat get it only once the game has loaded
 * (lw_wii_list_remember), so a zip that cannot be read is not the one the
 * list starts on next time. HOME counts only once it has been up during
 * this showing: the HOME that closed an error screen, still held, does not
 * leave the list. After lw_wii_video_init; the list's screen is gone when
 * it returns.
 *
 * test_keys (--test-list, else NULL): core/test_keys.h's scripts, the
 * first for the list's first showing, the next for the next showing (after
 * a "Quit game", or HOME and a console picked again), e.g.
 * "held-a,down,a,a|a,a" (A opens the details, A again on Play); no script
 * for a showing is a failure. test_shot (or
 * NULL): the screen at the 10th refresh of the first showing, as
 * lw_wii_video_screenshot. With test_keys, nothing picked in 600 refreshes
 * is a failure.
 *
 * A opens the game's details (#16, part 2): its battery save and save
 * states read from base/saves/<system>/<core> (and base/saves, if its core
 * adopts v0.1.0's) and base/states/<system>/<core>. HOME there goes back
 * to the list. Play picks the game (*state -1), Last state the game and its
 * newest save state (*state its slot, from 0). */
enum lw_wii_list lw_wii_game_list(const char *base, const struct lw_wii_console *consoles,
                                  size_t n, size_t console, const char *all,
                                  const struct lw_list_look *look, bool (*stop)(void),
                                  const char *test_keys, const char *test_shot, char *rom,
                                  size_t size, int *state);
/* The game last picked in the list loaded: its name goes to its console's
 * base/last-game/<system>.dat and the console to base/last-console.dat
 * (once; nothing if none was picked since, and no write if they hold it
 * already). */
void lw_wii_list_remember(const char *base);
/* A --test-list or --test-consoles value that the screens take. */
bool lw_wii_list_test_valid(const char *keys);

/* ---- covers.c --------------------------------------------------------- */

struct lw_cover_rect;

/* The covers of a console's games (#16, core/cover.h): base/covers/<system>/,
 * read as the list shows them. lw_wii_covers_close frees them all (and
 * logs how many were read, how many games had none, the time it took). */
void lw_wii_covers_open(const char *base, const char *system);
void lw_wii_covers_close(void);
/* Before each draw of the list: the covers drawn from here on are kept
 * first when memory is short. */
void lw_wii_covers_frame(void);
/* Game number game's cover (its file name: the cover's has its stem), read
 * if it is not yet: its picture's size, or false (none, or it cannot be
 * read: logged). */
bool lw_wii_covers_load(size_t game, const char *file_name, unsigned *w, unsigned *h);
/* A loaded cover, to draw at rectangle at: false if it is not loaded (it
 * may have been dropped for room: load it again). */
bool lw_wii_covers_get(size_t game, const struct lw_cover_rect *at, struct lw_wii_video_cover *out);

/* ---- home.c ----------------------------------------------------------- */

/* The HOME menu's screen buffer, once (after lw_wii_video_init, before the
 * first game): false (logged) without memory, and then HOME does nothing. */
bool lw_wii_home_prepare(void);
/* What the HOME menu (#79, core/menu.h) did. */
enum lw_wii_home {
	LW_WII_HOME_RESUME,
	LW_WII_HOME_RESET,
	LW_WII_HOME_QUIT,  /* Quit game: back to the game list */
	LW_WII_HOME_LOADED, /* Load state (#103): the game goes on from the state */
	LW_WII_HOME_STOP,  /* the console's Reset or Power: the program ends */
	LW_WII_HOME_FAILED /* logged; the game resumes */
};
/* The achievements as the HOME menu shows them. */
struct lw_wii_account {
	bool available; /* not turned off for the run (--no-achievements) */
	bool on;        /* the setting (settings.cfg) */
	bool started;   /* the network worker and rc_client run (lw_wii_ra_start) */
	bool online;    /* the network is up */
	struct lw_cheevos_summary sum; /* when started */
};
/* While the menu is open, each refresh, for the work that goes on with the
 * game paused (achievements' timers and answers, the battery save, the
 * log); and the achievements' state and setting. */
struct lw_wii_home_hooks {
	bool (*stop)(void); /* the console's Reset or Power */
	void (*tick)(void);
	void (*account)(struct lw_wii_account *out);
	/* Achievements turned on or off on the Achievements screen: saved to
	 * settings.cfg and applied to the game (on: started if they were not,
	 * and the game's achievements loaded). false if the setting could not
	 * be saved (it still applies to this run). */
	bool (*set_achievements)(bool on);
	/* Save states (#103), NULL for none: what the slot box shows of a slot,
	 * and Save state and Load state into or from it (on this thread: the
	 * game is paused). */
	void (*slot)(unsigned slot, struct lw_menu_slot *out);
	enum lw_savestate_result (*save_state)(unsigned slot);
	enum lw_savestate_result (*load_state)(unsigned slot);
};
/* The HOME menu over the paused game until resumed or an item chosen; its
 * Achievements item opens the Achievements screen (#80: on/off, log in on
 * the on-screen keyboard, log out); Save state and Load state (#103) stay
 * in it, a load resumes the game. game: its file name. test_keys
 * (--test-menu, else NULL): core/test_keys.h's script number test_which
 * (from 0, one per time the menu opens), through every
 * screen (it waits while a login is under way); nothing chosen in
 * TEST_LIMIT refreshes then resumes (logged as a failure). test_shot (or
 * NULL): the menu's screen at its 10th refresh, and FILE-account-N.ppm
 * and FILE-keyboard-N.ppm (FILE: test_shot without .ppm; N from 1, up to
 * 4) each time those screens show; with test_keys, no clock and a steady cursor (the screens are the
 * same at every run). The game's sound is paused before and its last
 * picture stays under the menu. */
enum lw_wii_home lw_wii_home_menu(const char *game, const struct lw_wii_home_hooks *hooks,
                                  const char *test_keys, unsigned test_which,
                                  const char *test_shot);

#endif
