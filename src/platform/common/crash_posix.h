/* Crash reports on the PC (#39): a fatal signal (SIGSEGV, SIGBUS, SIGFPE,
 * SIGILL, SIGABRT) writes core/crash.h's report to stderr, where the log
 * goes, then ends the program by that signal as it would have.
 *
 * The handler runs on a stack of its own in the main thread (a stack
 * overflow there still reports; in another thread it does not) and calls
 * only async-signal-safe functions, plus backtrace(), loaded at
 * install so that it does not load anything in the handler. With
 * AddressSanitizer (make SANITIZE=1) nothing is installed: its own report
 * says more. */
#ifndef LUWII_PLATFORM_COMMON_CRASH_POSIX_H
#define LUWII_PLATFORM_COMMON_CRASH_POSIX_H

/* Installs the handler. Call once, early in main. */
void lw_crash_posix_install(void);

/* The core of the game running, for the report ("" or NULL: none). The
 * string must last (a core's name does). */
void lw_crash_posix_set_core(const char *name);

/* --test-crash: writes to address 0, the planted crash of the tests. */
void lw_crash_posix_test(void);

#endif
