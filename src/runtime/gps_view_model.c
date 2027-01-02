#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "model/gps_view_model.h"
#include "runtime/app.h"            /* DRIFT_MAX_PPM, PULSE_DRIFT_* */
#include "runtime/calibration_gate.h"
#include "runtime/gps_history.h"
#include "runtime/receiver_clock.h"

/* A reading older than this is not what is so now. */
#define RECENT_SECONDS 65.0

static void row(struct gps_view_model *out, const char *label,
                enum gps_tone tone, const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));

static void row(struct gps_view_model *out, const char *label,
                enum gps_tone tone, const char *fmt, ...) {
    struct gps_view_row *r;
    va_list args;

    if (out->row_count >= GPS_VIEW_ROWS)
        return;
    r = &out->rows[out->row_count++];
    r->label = label;
    r->tone = tone;
    va_start(args, fmt);
    vsnprintf(r->text, sizeof(r->text), fmt, args);
    va_end(args);
}

static void how_long(char *out, size_t size, double seconds) {
    if (seconds < 90.0)
        snprintf(out, size, "%.0f s", seconds);
    else if (seconds < 5400.0)
        snprintf(out, size, "%.0f min", seconds / 60.0);
    else
        snprintf(out, size, "%.1f h", seconds / 3600.0);
}

/* How long the last look's fix, or the want of one, has lasted. */
static double lasted(const struct gps_history *h, double now) {
    long long i, first = h->count - gps_history_held(h);
    const struct gps_look *last;
    double since;

    if (h->count == 0)
        return 0.0;
    last = gps_history_look(h, h->count - 1);
    since = last->at;
    for (i = h->count - 2; i >= first; i--) {
        const struct gps_look *look = gps_history_look(h, i);

        if (look->fix != last->fix || look->answered != last->answered)
            break;
        since = look->at;
    }
    return now > since ? now - since : 0.0;
}

/* The crystal's error over the last minute, as the drift check reads it. -1
   with too few pulses to say. */
static int crystal_now(const struct gps_history *h, double now,
                       double *crystal_ppm) {
    double recent[PULSE_DRIFT_RECENT], spread;
    long long i, first = h->count - gps_history_held(h);
    int n = 0;

    for (i = h->count - 1; i >= first && n < PULSE_DRIFT_RECENT; i--) {
        const struct gps_look *look = gps_history_look(h, i);

        /* What came before a gap is from before it. */
        if (now - look->at > RECENT_SECONDS || !look->fix)
            break;
        if (look->crystal)
            recent[n++] = (double)look->crystal_ppm;
    }
    if (n < PULSE_DRIFT_MIN_READINGS)
        return -1;
    robust_center_spread(recent, n, crystal_ppm, &spread);
    return 0;
}

static void crystal_rows(const struct gps_history *h, double applied_ppm,
                         double now, int fix, struct gps_view_model *out) {
    double crystal, off;

    if (crystal_now(h, now, &crystal) < 0) {
        row(out, "Crystal", GPS_TONE_NONE, "%s",
            fix ? "timing the pulse" : "needs a fix");
        row(out, "Correction in force", GPS_TONE_PLAIN, "%+g ppm", applied_ppm);
        return;
    }
    row(out, "Crystal", GPS_TONE_PLAIN, "%+.2f ppm, %s", crystal,
        crystal < 0.0 ? "slow" : "fast");
    off = fabs(applied_ppm - crystal);
    row(out, "Correction in force",
        off >= DRIFT_MAX_PPM ? GPS_TONE_BAD : GPS_TONE_GOOD,
        "%+g ppm, %.2f ppm off", applied_ppm, off);
    if (off >= DRIFT_MAX_PPM)
        snprintf(out->advice, sizeof(out->advice),
                 "Frequencies read %.1f ppm %s. Measure on GPS, on the "
                 "Calibration tab, would correct it.", off,
                 applied_ppm > crystal ? "high" : "low");
}

static void computer_row(const struct gps_history *h, double now, int fix,
                         struct gps_view_model *out) {
    long long i, first = h->count - gps_history_held(h);

    for (i = h->count - 1; i >= first; i--) {
        const struct gps_look *look = gps_history_look(h, i);
        double off = fabs((double)look->clock_seconds);
        const char *side = look->clock_seconds < 0.0f ? "behind" : "ahead of";

        if (now - look->at > RECENT_SECONDS || !look->fix)
            break;
        if (!look->clock)
            continue;
        if (off < 1.0)
            row(out, "This computer", GPS_TONE_PLAIN, "%.1f ms %s GPS",
                off * 1e3, side);
        else
            row(out, "This computer", GPS_TONE_BAD, "%.3f s %s GPS", off,
                side);
        return;
    }
    row(out, "This computer", GPS_TONE_NONE, "%s",
        fix ? "waiting for a pulse" : "needs a fix");
}

static void readings(const struct receiver_clock *clock,
                     const struct gps_history *h, double applied_ppm,
                     double now, struct gps_view_model *out) {
    const struct device_clock *c = &clock->last;
    int fix = c->gps_answered && c->gps_fix;
    char lasting[24], utc[40] = "";

    how_long(lasting, sizeof(lasting), lasted(h, now));
    if (!c->gps_answered)
        row(out, "Fix", GPS_TONE_BAD, "the GPS is not answering, for %s",
            lasting);
    else
        row(out, "Fix", fix ? GPS_TONE_GOOD : GPS_TONE_BAD, "%s, for %s",
            fix ? "yes" : "none", lasting);
    if (!c->gps_answered)
        row(out, "Satellites in use", GPS_TONE_NONE, "--");
    else
        row(out, "Satellites in use", GPS_TONE_PLAIN, "%d", c->gps_satellites);
    if (fix && c->gps_hdop > 0.0)
        row(out, "HDOP", GPS_TONE_PLAIN, "%.1f", c->gps_hdop);
    else
        row(out, "HDOP", GPS_TONE_NONE, "--");
    if (fix && c->gps_utc > 0 && h->count > 0) {
        /* Carried on from the last look, which is up to five seconds old. */
        time_t at = (time_t)((double)(c->gps_utc / 1000000000LL) + now -
                             gps_history_look(h, h->count - 1)->at);
        struct tm tm;

        if (gmtime_r(&at, &tm))
            strftime(utc, sizeof(utc), "%Y-%m-%d %H:%M:%S", &tm);
    }
    row(out, "UTC", utc[0] ? GPS_TONE_PLAIN : GPS_TONE_NONE, "%s",
        utc[0] ? utc : fix ? "--" : "needs a fix");
    if (clock->pulse == RECEIVER_PULSE_ARRIVING)
        row(out, "Pulse", GPS_TONE_GOOD, "arriving");
    else if (clock->pulse == RECEIVER_PULSE_ABSENT)
        row(out, "Pulse", GPS_TONE_BAD, "none");
    else
        row(out, "Pulse", GPS_TONE_NONE, "--");
    crystal_rows(h, applied_ppm, now, fix, out);
    computer_row(h, now, fix, out);
    if (c->gps_answered && !fix)
        snprintf(out->advice, sizeof(out->advice),
                 "A first fix takes minutes, and a clear view of the sky.");
}

static void widen(int *have, double *low, double *high, double value) {
    if (!*have || value < *low)
        *low = value;
    if (!*have || value > *high)
        *high = value;
    *have = 1;
}

static void chart_points(const struct gps_history *h, double now,
                         struct gps_view_model *out) {
    int held = gps_history_held(h);
    /* Groups begin on a multiple of their length, counted from the first look
       ever, so a point does not change as it moves left. */
    int group = held / (GPS_VIEW_POINTS - 1) + 1;
    long long i;
    struct gps_view_point *p = NULL;

    for (i = h->count - held; i < h->count; i++) {
        const struct gps_look *look = gps_history_look(h, i);

        if (!p || i % group == 0) {
            if (out->point_count == GPS_VIEW_POINTS)
                return;
            p = &out->points[out->point_count++];
            memset(p, 0, sizeof(*p));
            p->fix = 1;
            p->satellites = look->satellites;
        }
        p->age = now - look->at;
        p->correction = (double)look->applied_ppm;
        if (look->satellites < p->satellites)
            p->satellites = look->satellites;
        if (!look->fix) {
            p->fix = 0;
            continue;
        }
        if (look->hdop > 0.0f) {
            double best = 0.0;

            widen(&p->have_hdop, &best, &p->hdop, (double)look->hdop);
        }
        if (look->crystal)
            widen(&p->have_crystal, &p->crystal_low, &p->crystal_high,
                  (double)look->crystal_ppm);
        if (look->clock)
            widen(&p->have_clock, &p->clock_low, &p->clock_high,
                  (double)look->clock_seconds * 1e3);
    }
}

void gps_view_model_build(const struct receiver_clock *clock,
                          const struct gps_history *history,
                          double applied_ppm, double now,
                          struct gps_view_model *out) {
    out->row_count = out->point_count = 0;
    out->advice[0] = '\0';
    if (!clock->known || !clock->last.has_gps)
        return;
    readings(clock, history, applied_ppm, now, out);
    chart_points(history, now, out);
}

void gps_position_view_build(const struct receiver_clock *clock,
                             struct gps_position_view *out) {
    const struct nmea_position *p = &clock->last.position;

    memset(out, 0, sizeof(*out));
    if (!clock->known || !clock->last.gps_answered || !clock->last.gps_fix ||
        !p->known) {
        snprintf(out->note, sizeof(out->note),
                 "not known: the GPS has no fix");
        return;
    }
    out->known = 1;
    out->latitude = p->latitude;
    out->longitude = p->longitude;
    out->has_altitude = p->has_altitude;
    out->altitude_m = p->altitude_m;
}
