#ifndef DEBUG_LOG_H
#define DEBUG_LOG_H

#include <stddef.h>

/*
 * A record of what the program was told and what it did.
 *
 * Off unless --debug-log names a file, and costs nothing when off.
 *
 * One line per event, keyword first, the same shape the survey records use:
 * every retune with its outcome, every calibration step, every change of tab a
 * Viewer asked for. It must never become a trace of every block -- a log
 * nobody can read is a log nobody reads.
 */

/* Open a log. "-" writes to stderr. Returns 0, or negative and prints why. */
int debug_log_open(const char *path);
void debug_log_close(void);
int debug_log_active(void);

/* One line: a keyword, then whatever describes it. The timestamp is added. */
void debug_log_write(const char *keyword, const char *format, ...)
    __attribute__((format(printf, 2, 3)));

#endif
