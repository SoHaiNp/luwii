/* Keeping the last few logs: before a run opens dir/stem.log, the previous
 * ones move up (stem.log to stem.1.log, stem.1.log to stem.2.log, ...) and
 * the oldest goes. Pure C (stdio), unit tested on Linux. */
#ifndef LW_WII_LOG_ROTATE_H
#define LW_WII_LOG_ROTATE_H

#include <stdbool.h>
#include <stddef.h>

/* keep counts every log, the one about to be written included: with 5,
 * stem.log and stem.1.log to stem.4.log remain. Missing files are skipped.
 * On the first failure it stops, puts the step that failed in err and
 * returns false: stem.log may still be there (the oldest may be gone), so
 * the caller should then add to it rather than overwrite it. keep below 2:
 * nothing is kept, nothing done. */
bool lw_log_rotate(const char *dir, const char *stem, unsigned keep, char *err, size_t err_size);

#endif
