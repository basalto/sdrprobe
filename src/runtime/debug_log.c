#include "runtime/debug_log.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static FILE *sink;
static double started;

static double now_seconds(void) {
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0.0;
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

int debug_log_open(const char *path) {
    if (!path || !*path)
        return -1;
    if (strcmp(path, "-") == 0) {
        sink = stderr;
    } else {
        sink = fopen(path, "w");
        if (!sink) {
            fprintf(stderr, "Cannot write the debug log %s\n", path);
            return -1;
        }
    }
    started = now_seconds();
    return 0;
}

void debug_log_close(void) {
    if (sink && sink != stderr)
        fclose(sink);
    sink = NULL;
}

int debug_log_active(void) {
    return sink != NULL;
}

void debug_log_write(const char *keyword, const char *format, ...) {
    va_list args;

    if (!sink)
        return;
    fprintf(sink, "%9.3f  %-8s  ", now_seconds() - started,
            keyword ? keyword : "?");
    va_start(args, format);
    vfprintf(sink, format, args);
    va_end(args);
    fputc('\n', sink);
    /* Flushed every line on purpose: the log is most wanted when the program
       is about to do something that stops it, and a buffer that dies with it
       is the one thing this must not be. */
    fflush(sink);
}
