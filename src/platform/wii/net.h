/* The Wii's network: libogc's net_* calls under the shared HTTP client
 * (core/http_client.h) and queue (core/http_queue.h), the Wii twin of
 * platform/common/http_posix.h.
 *
 * lw_http_wii_start starts a worker thread (LWP, at a lower priority than
 * the main thread, so it only runs while the main thread waits, e.g. for
 * the next vertical blank). The worker first brings the network up
 * (net_init: DHCP, as the console's settings say; this takes a second or
 * more, is logged with its time, gives up after two ~13 s waits with no
 * address, and is aborted at once by stop), then runs the queue's requests:
 *
 *   - names through core/net_resolve.h (IPv4 literals without DNS, failed
 *     lookups retried within the connect timeout: the console's first ones
 *     fail);
 *   - non-blocking sockets: connect polled in 100 ms steps (checking the
 *     timeout and the queue's stop) over each address of the name, each
 *     recv and send waits at most 50 ms and moves at most 32 KB (one IOS
 *     call: libogc loses data when it splits a larger one);
 *   - every step traced at debug level (module "net"): the network's
 *     address and time to come up, each lookup, each connect's result
 *     with its time and number of net_connect calls.
 *
 * If the network does not come up, requests fail with "could not connect"
 * (and the reason is logged). The worker tries again (#92) with the first
 * request at least 60 s after the failure, the pause doubling up to 5 min,
 * before the request's timeouts start (lw_net_ops.prepare): always on the
 * worker, so never more than one bring-up at a time and never on the
 * game's thread; requests in between fail at once.
 *
 * The log lock is installed by start
 * (LWP mutex); lw_http_wii_stop cancels what is left, waits for the worker
 * (never longer than it is told: a worker stuck in libogc is left behind,
 * with a warning saying what it was doing) and shuts the network down.
 */
#ifndef LUWII_PLATFORM_WII_NET_H
#define LUWII_PLATFORM_WII_NET_H

#include <stdbool.h>

#include <gccore.h>
#include <ogc/cond.h>

#include "core/http_queue.h"

struct lw_http_wii {
	struct lw_http_queue queue;
	lwp_t thread;
	mutex_t mutex;
	cond_t cond;
	bool running;
	volatile bool finished; /* the worker has returned */
};

/* false (with a log line) if the settings are invalid or the thread could
 * not start. */
bool lw_http_wii_start(struct lw_http_wii *h, const struct lw_http_config *config);
/* Cancels the waiting requests and waits up to wait_ms for the worker (a
 * request in progress stops within ~100 ms; aborting the network bring-up
 * waits for the IOS call in progress, so while it is being aborted the
 * wait goes on up to 15 s more, with a warning; a DNS lookup in progress
 * cannot be interrupted),
 * then delivers the cancelled answers, shuts the network down and logs the
 * time: true. If the worker is still busy after wait_ms, a warning saying
 * what it is doing, and false: it is left running and nothing of it may be
 * used again (the program is closing). Nothing, and true, if not running. */
bool lw_http_wii_stop(struct lw_http_wii *h, unsigned wait_ms);
/* The network is up (the worker brought it up and it is not stopped). */
bool lw_http_wii_online(void);
/* The next request brings the network up again without waiting for the
 * pause, if it is down (a login the user asked for). Main thread. */
void lw_http_wii_retry_now(void);
/* Tests (--test-net-fail N, --test-retry-ms MS): the first count bring-ups
 * fail at once with -24 (as IOS's after its ~30 s wait on a real Wii);
 * pause_ms (0: 60 s) is the first pause before the next. Before start. */
void lw_http_wii_test_fail(unsigned count, unsigned pause_ms);
/* Tests (--test-net-stall): the worker's first name lookup sleeps ms,
 * uninterruptibly, before asking, as a DNS lookup that hangs would. */
void lw_http_wii_test_stall(unsigned ms);

/* Installs the log lock (an LWP mutex; lw_log_lock takes it, for code
 * that touches the log's buffered lines itself, as main.c and its log
 * writer thread do). main.c installs it at start; safe to call again;
 * call it before a second thread starts. false (logged) if the
 * mutex could not be made: then no thread may log, and start fails. */
bool lw_wii_log_lock_install(void);

#endif
