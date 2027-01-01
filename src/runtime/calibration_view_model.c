#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <string.h>

#include "model/calibration_view_model.h"
#include "runtime/app.h"
#include "runtime/calibration_gate.h"
#include "runtime/installation.h"
#include "runtime/startup_session.h"

/*
 * The Calibration overlay's staged reference, its residual buffer and its
 * verdict, gathered once.
 *
 * In `runtime/` and not beside the model it fills: a builder reads the
 * application's state and a contract may not (ADR-0028).
 */

void calibration_view_model_build(const struct calibration *cal, double now,
                                  double applied_ppm, int gsm_scanning,
                                  const struct calibration_lock *staged,
                                  struct calibration_view_model *out) {
    const struct calibration_tracker *t = &cal->track;
    double elapsed = cal->started_at > 0.0 ? now - cal->started_at : 0.0;
    const char *unmet;
    double ppm[3], low, high;
    int count = 0, i;

    memset(out, 0, sizeof(*out));

    out->open = cal->open;
    out->running = cal->running;

    out->technology = cal->technology;
    snprintf(out->channel, sizeof(out->channel), "%s", cal->channel);
    out->band = cal->band;
    out->scanning = cal->lte_scanning || gsm_scanning;
    out->searching = cal->searching;
    out->expected_hz = cal->expected_hz;
    out->measured_hz = cal->measured_hz;
    out->offset_hz = cal->offset_hz;
    out->have_level = cal->technology == 0 && !cal->searching &&
                      cal->measured_hz > 0.0 && cal->peak_dbfs < 0.0f;
    if (out->have_level) {
        out->peak_dbfs = cal->peak_dbfs;
        out->floor_dbfs = cal->floor_dbfs;
        out->prominence_db = cal->prominence_db;
    }
    snprintf(out->status, sizeof(out->status), "%s", cal->status);

    /*
     * What measured them. ADR-0004's rule is that a buffer must be
     * source-homogeneous, so naming the source is not a detail: a mixed
     * buffer passes the gate while suggesting a correction belonging to
     * neither reference.
     */
    snprintf(out->source, sizeof(out->source), "%s",
             calibration_source_name(t->source));
    /*
     * This block's residual *and* the median over the ring. Both, because
     * the sequence is what shows whether the scatter is the estimator or
     * the crystal -- which is why `--calibrate` prints every measurement
     * rather than a summary.
     */
    out->observed_ppm = cal->expected_hz
                            ? cal->offset_hz / (double)cal->expected_hz * 1e6
                            : calibration_tracker_latest(t);
    out->centre_ppm = t->recent_center;
    out->sem_ppm = t->recent_sem;
    out->spread_ppm = t->recent_spread;
    out->measurements = t->measurements;
    out->residuals = t->recent_count;
    /* The quality the gate weighs is the source's own: a tone lock's
       confidence, or a carrier's prominence over its floor. */
    out->quality = t->source == CALIBRATION_SOURCE_CENTROID
                       ? (double)cal->prominence_db
                       : (double)cal->reference_quality;

    /* A search is not over while a second reference may still refuse it. */
    out->locked = !cal->searching &&
                  calibration_is_stable(elapsed, t->measurements,
                                        t->recent_count, t->recent_sem,
                                        t->source, (float)out->quality);
    /*
     * And which clause is still unsatisfied. Empty once it locks, because
     * then there is none -- a reader who sees a name there knows there is
     * something still to wait for or to fix, and which.
     */
    unmet = calibration_gate_unmet(elapsed, t->measurements, t->recent_count,
                                   t->recent_sem, t->source,
                                   (float)out->quality);
    if (unmet)
        snprintf(out->unmet, sizeof(out->unmet), "%s", unmet);

    out->suggested_ppm = cal->suggested_ppm;
    out->applied_ppm = applied_ppm;
    if (staged->valid)
        snprintf(out->staged_note, sizeof(out->staged_note),
                 "%+g PPM staged, not applied yet: press Apply on the "
                 "Settings tab", staged->ppm);

    out->gsm_valid = cal->gsm_valid;
    out->gsm_ppm = cal->gsm_ppm;
    out->gsm_arfcn = cal->gsm_arfcn;
    out->lte_valid = cal->lte_valid;
    out->lte_ppm = cal->lte_ppm;
    out->lte_earfcn = cal->lte_earfcn;
    out->gps_valid = cal->gps_valid;
    out->gps_ppm = cal->gps_ppm;
    /*
     * How far apart the references are, and only when there are two or more.
     * One reference that has measured is not a disagreement, and reporting
     * a gap of `0 - 32` as though it were would be the most misleading
     * number on the screen.
     */
    if (cal->gsm_valid)
        ppm[count++] = cal->gsm_ppm;
    if (cal->lte_valid)
        ppm[count++] = cal->lte_ppm;
    if (cal->gps_valid)
        ppm[count++] = cal->gps_ppm;
    out->have_both = count >= 2;
    if (out->have_both) {
        low = high = ppm[0];
        for (i = 1; i < count; i++) {
            low = ppm[i] < low ? ppm[i] : low;
            high = ppm[i] > high ? ppm[i] : high;
        }
        out->references_apart_ppm = high - low;
        /* The same distance Auto asks of its own two. */
        snprintf(out->references_note, sizeof(out->references_note),
                 high - low <= STARTUP_AGREE_PPM
                     ? "they agree to %.1f ppm"
                     : "they disagree by %.1f ppm, which is the most useful "
                       "thing any has said", high - low);
    }

    snprintf(out->health, sizeof(out->health), "%s",
             calibration_health_name(cal->drift_health));
    snprintf(out->drift_notice, sizeof(out->drift_notice), "%s",
             cal->drift_notice);
}

/* A sentence or a row the model has no room for would be cut without a word. */
typedef char passed_over_fits[
    sizeof(((struct calibration_view_model *)0)->passed) ==
            sizeof(((struct startup_session *)0)->passed) ? 1 : -1];

void calibration_passed_build(const struct startup_session *search,
                              struct calibration_view_model *out) {
    int n = search->passed_count;

    out->passed_count = n;
    if (n > 0)
        snprintf(out->passed_note, sizeof(out->passed_note),
                 "Auto passed over %d channel%s%s:", n, n == 1 ? "" : "s",
                 n > STARTUP_PASSED_MAX ? ", the last of them" : "");
    else
        out->passed_note[0] = '\0';
    memcpy(out->passed, search->passed, sizeof(out->passed));
}

void calibration_gps_build(const struct receiver_clock *clock,
                           struct calibration_view_model *out) {
    out->gps_offered = clock->known && clock->last.has_pulse;
}

void calibration_claim_build(const struct installation *inst,
                             struct calibration_view_model *out) {
    double ppm = 0;

    if (installation_identified(inst) &&
        installation_mentions_legacy(inst, 0, &ppm))
        snprintf(out->claim_label, sizeof(out->claim_label), "Claim %+g PPM",
                 ppm);
}
