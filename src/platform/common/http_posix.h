/* HTTP for the PC programs: POSIX sockets for lw_http_perform and a worker
 * thread (pthreads) that runs the request queue. The Wii has its own
 * sockets and threads; everything else is shared (src/core/http*.h). */
#ifndef LUWII_PLATFORM_COMMON_HTTP_POSIX_H
#define LUWII_PLATFORM_COMMON_HTTP_POSIX_H

#include <pthread.h>
#include <stdbool.h>

#include "core/http_queue.h"

struct lw_http_posix {
	struct lw_http_queue queue; /* submit and poll on it directly */
	pthread_mutex_t mutex;
	pthread_cond_t cond;
	pthread_t thread;
	bool running;
};

/* The socket layer alone (also usable without the queue). */
const struct lw_net_ops *lw_net_posix(void);

/* Starts the worker thread, after installing a log lock (the worker logs
 * at debug level). false (and a log line) on failure. */
bool lw_http_posix_start(struct lw_http_posix *h, const struct lw_http_config *config);
/* Closes the queue, waits for the worker (a request in progress stops
 * within ~100 ms; name resolution cannot be interrupted) and delivers the
 * remaining answers, cancelled, through their callbacks. Never call it from
 * one of those callbacks. Afterwards the queue must not be used until
 * lw_http_posix_start runs again. */
void lw_http_posix_stop(struct lw_http_posix *h);

#endif
