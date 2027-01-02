#include "tech/gsm_scan_session.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "core/hertz.h"
#include "core/sdr_dsp.h"
#include "tech/gsm_dsp.h"

void gsm_scan_session_clear(struct gsm_scan_session *s) {
    int arfcn;

    memset(s, 0, sizeof(*s));
    for (arfcn = 0; arfcn <= SCAN_ARFCN_LAST; arfcn++)
        s->power[arfcn] = SCAN_SENTINEL_DBFS;
}

static void want_step(struct gsm_scan_session *s, struct gsm_scan_event *out) {
    s->tuned = 0;
    out->retune_hz = hertz_of(scan_plan_step_centre(&s->plan,
                                                             s->step));
}

static void next_step(struct gsm_scan_session *s, struct gsm_scan_event *out) {
    if (s->step + 1 >= s->plan.step_count) {
        s->running = 0;
        out->finished = 1;
        return;
    }
    s->step++;
    want_step(s, out);
}

int gsm_scan_session_begin(struct gsm_scan_session *s, double sample_rate,
                           struct gsm_scan_event *out) {
    struct scan_plan plan;

    memset(out, 0, sizeof(*out));
    if (scan_plan_make(sample_rate, &plan) != SCAN_PLAN_OK)
        return -1;
    gsm_scan_session_clear(s);
    s->plan = plan;
    s->running = 1;
    want_step(s, out);
    return 0;
}

void gsm_scan_session_tuned(struct gsm_scan_session *s, double now) {
    s->tuned = 1;
    s->step_started = now;
}

void gsm_scan_session_refused(struct gsm_scan_session *s, const char *why,
                              struct gsm_scan_event *out) {
    memset(out, 0, sizeof(*out));
    if (!s->running)
        return;
    s->refused++;
    snprintf(s->why, sizeof(s->why), "%.95s",
             why && why[0] ? why : "no reason given");
    next_step(s, out);
}

static void measure(struct gsm_scan_session *s,
                    const struct gsm_scan_block *block) {
    double centre = block->centre_hz;
    int arfcn;

    sdr_dsp_channel_powers(block->spectrum, SDR_DSP_FFT_SIZE,
                           centre - block->sample_rate / 2.0,
                           centre + block->sample_rate / 2.0,
                           centre - s->plan.accept_half_hz,
                           centre + s->plan.accept_half_hz,
                           GSM900_BASE_HZ, GSM900_ARFCN_SPACING_HZ,
                           SCAN_ARFCN_FIRST, SCAN_ARFCN_LAST, s->power);
    for (arfcn = SCAN_ARFCN_FIRST; arfcn <= SCAN_ARFCN_LAST; arfcn++) {
        double channel = GSM900_BASE_HZ +
                         (double)arfcn * GSM900_ARFCN_SPACING_HZ;
        struct gsm_fcch_result fcch;

        if (!scan_plan_covers(&s->plan, centre, channel))
            continue;
        gsm_fcch_detect(block->i_samples, block->q_samples, block->pair_count,
                        block->sample_rate, channel - centre + GSM_FCCH_TONE_HZ,
                        GSM_FCCH_SEARCH_HALF_HZ, &fcch);
        s->bcch_conf[arfcn] = scan_hold_confidence(s->bcch_conf[arfcn],
                                                   fcch.confidence);
    }
}

void gsm_scan_session_tick(struct gsm_scan_session *s,
                           const struct gsm_scan_block *block, double now,
                           struct gsm_scan_event *out) {
    enum scan_step_phase phase;

    memset(out, 0, sizeof(*out));
    if (!s->running || !s->tuned)
        return;
    phase = scan_step_phase_at(now - s->step_started, s->step,
                               s->plan.step_count);
    if (phase == SCAN_STEP_SETTLING)
        return;
    /* The block that comes as the step ends is as good as any other. */
    if (block)
        measure(s, block);
    if (phase != SCAN_STEP_PROBING)
        next_step(s, out);
}
