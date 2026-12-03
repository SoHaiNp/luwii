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
 * (and the reason is logged once). The log lock is installed by start
 * (LWP mutex); lw_http_wii_stop cancels what is left, joins the worker and
 * shuts the network down.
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
};

/* false (with a log line) if the settings are invalid or the thread could
 * not start. */
bool lw_http_wii_start(struct lw_http_wii *h, const struct lw_http_config *config);
/* Cancels the waiting requests, waits for the worker (a request in progress
 * stops within ~100 ms, bringing the network up is aborted within ~100 ms;
 * a DNS lookup in progress cannot be interrupted), delivers the cancelled
 * answers and shuts the network down.
 * Nothing if not running. */
void lw_http_wii_stop(struct lw_http_wii *h);

/* Installs the log lock (an LWP mutex; lw_log_lock takes it, for code
 * that writes the log's buffered lines itself, as main.c does). Safe to
 * call again; call it before a second thread starts. false (logged) if the
 * mutex could not be made: then no thread may log, and start fails. */
bool lw_wii_log_lock_install(void);

#endif
