#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "runtime/signal_pick.h"
#include "core/signal_probe.h"

void signal_pick_close(struct signal_pick *pick) {
    iq_snapshot_free(pick->snap);
    pick->snap = NULL;
    pick->menu_open = 0;
    pick->report_open = 0;
}

void signal_pick_say(struct signal_pick *pick, const char *text, double now) {
    snprintf(pick->notice, sizeof(pick->notice), "%s", text);
    pick->notice_at = now;
}

int signal_pick_open(struct signal_pick *pick, struct iq_ring *ring,
                     double hz, double age_seconds, const char *technology,
                     char *error, size_t cap) {
    double held = iq_ring_available_seconds(ring);
    struct iq_snapshot *snap;

    if (age_seconds < 0.0)
        age_seconds = 0.0;
    /* The ring would answer with the oldest it has, which is a different
       moment -- and after a retune, a different frequency. */
    if (held <= 0.0 || age_seconds > held) {
        snprintf(error, cap, "that row is %.1f s old and the samples kept go "
                             "back %.1f s", age_seconds, held);
        return -1;
    }
    snap = iq_ring_extract_snapshot(ring, age_seconds, SIGNAL_PICK_SECONDS);
    if (!snap) {
        snprintf(error, cap, "the samples for that row could not be kept");
        return -1;
    }
    /* Only now: a refusal leaves whatever was picked before, which another
       page may be reading. */
    signal_pick_close(pick);
    pick->snap = snap;
    pick->hz = hz;
    pick->age_seconds = age_seconds;
    snprintf(pick->technology, sizeof(pick->technology), "%s",
             technology ? technology : "raw");
    pick->menu_open = 1;
    return 0;
}

static int nothing_picked(const struct signal_pick *pick, char *error,
                          size_t cap) {
    if (pick->snap)
        return 0;
    snprintf(error, cap, "no signal is picked");
    return 1;
}

int signal_pick_save(struct signal_pick *pick, double now, char *error,
                     size_t cap) {
    time_t when = time(NULL);
    struct tm local;
    char stamp[32], path[64], said[128];

    if (nothing_picked(pick, error, cap))
        return -1;
    mkdir("captures", 0755);
    localtime_r(&when, &local);
    strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &local);
    snprintf(path, sizeof(path), "captures/signal_%s.bin", stamp);
    errno = 0;
    if (iq_snapshot_save(pick->snap, path, pick->technology) < 0) {
        snprintf(error, cap, "cannot write %s: %s", path,
                 errno ? strerror(errno) : "it was cut short");
        return -1;
    }
    snprintf(said, sizeof(said), "saved %s   %.1f s", path,
             pick->snap->duration_seconds);
    signal_pick_say(pick, said, now);
    pick->menu_open = 0;
    if (!pick->report_open)
        signal_pick_close(pick);
    return 0;
}

int signal_pick_report(struct signal_pick *pick, char *error, size_t cap) {
    if (nothing_picked(pick, error, cap))
        return -1;
    if (signal_analysis_snapshot(pick->snap, pick->hz, pick->technology,
                                 &pick->result) < 0) {
        signal_pick_close(pick);
        snprintf(error, cap, "too few samples to report on");
        return -1;
    }
    pick->menu_open = 0;
    pick->report_open = 1;
    return 0;
}

static void line(struct signal_view_model *out, enum signal_report_tone tone,
                 const char *label, const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));

static void line(struct signal_view_model *out, enum signal_report_tone tone,
                 const char *label, const char *fmt, ...) {
    struct signal_report_line *l;
    va_list ap;

    if (out->line_count >= SIGNAL_REPORT_LINES)
        return;
    l = &out->lines[out->line_count++];
    l->tone = tone;
    snprintf(l->label, sizeof(l->label), "%s", label);
    va_start(ap, fmt);
    vsnprintf(l->text, sizeof(l->text), fmt, ap);
    va_end(ap);
}

void signal_view_model_build(const struct signal_pick *pick, double now,
                             struct signal_view_model *out) {
    const struct signal_analysis_result *r = &pick->result;

    memset(out, 0, sizeof(*out));
    if (pick->notice[0] && now - pick->notice_at < SIGNAL_NOTICE_SECONDS)
        snprintf(out->notice, sizeof(out->notice), "%s", pick->notice);
    if (!pick->snap)
        return;
    out->picked = 1;
    out->hz = pick->hz;
    if (!pick->report_open)
        return;
    out->reported = 1;
    line(out, SIGNAL_REPORT_PLAIN, "Frequency", "%.6f MHz  (%+.1f kHz)",
         pick->hz / 1e6,
         (pick->hz - (double)pick->snap->frequency_hz) / 1e3);
    line(out, SIGNAL_REPORT_PLAIN, "Timestamp", "%.2f s ago  (span %.1f s)",
         pick->age_seconds, r->duration_seconds);
    line(out, SIGNAL_REPORT_VERDICT, "Modulation", "%s", r->verdict_summary);
    if (r->has_technology_evidence)
        line(out, SIGNAL_REPORT_EVIDENCE, "", "%s", r->technology_finding);
    line(out, SIGNAL_REPORT_PLAIN, "Prominence", "%+.1f dB over noise floor",
         r->carrier_over_noise_db);
    line(out, SIGNAL_REPORT_PLAIN, "Standing",
         "%.1f%% of channel stands still", r->carrier_power_fraction * 100.0);
    /* Zero is a carrier's envelope, so one not measured may not read it. */
    if (!r->envelope_valid) {
        line(out, SIGNAL_REPORT_PLAIN, "Envelope", "too weak to measure");
        return;
    }
    line(out, SIGNAL_REPORT_PLAIN, "Envelope",
         "variation %.3f (noise is %.3f)", r->envelope_variation,
         SIGNAL_ENVELOPE_RAYLEIGH);
    line(out, SIGNAL_REPORT_PLAIN, "Peak / Mean", "%.1f dB",
         r->peak_over_mean_db);
}
