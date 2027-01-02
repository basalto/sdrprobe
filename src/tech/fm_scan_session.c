#include "tech/fm_scan_session.h"

#include <stdio.h>
#include <string.h>

#include "core/sdr_dsp.h"

static void nothing(struct fm_scan_event *out) {
    memset(out, 0, sizeof(*out));
    out->done_with = -1;
}

static void want(struct fm_scan_session *s, double hz,
                 struct fm_scan_event *out) {
    s->wanted_hz = hz;
    out->retune_hz = hz;
}

void fm_scan_session_clear(struct fm_scan_session *s) {
    memset(s, 0, sizeof(*s));
}

int fm_scan_session_begin(struct fm_scan_session *s, double sample_rate,
                          struct fm_scan_event *out) {
    int i;

    nothing(out);
    fm_scan_session_clear(s);
    if (fm_scan_plan_for(sample_rate, &s->plan) != FM_SCAN_OK) {
        snprintf(s->status, sizeof(s->status),
                 "The sample rate is too low to sweep the band.");
        return -1;
    }
    for (i = 0; i < FM_SCAN_CHANNELS; i++)
        s->power[i] = FM_SCAN_SENTINEL_DBFS;
    s->phase = FM_SCAN_SWEEP;
    snprintf(s->status, sizeof(s->status),
             "Sweeping %d steps, about %.0f s, then the carriers it finds",
             s->plan.step_count, fm_scan_sweep_seconds(&s->plan));
    want(s, s->plan.first_center_hz, out);
    return 0;
}

void fm_scan_session_tuned(struct fm_scan_session *s, double now) {
    s->step_started = now;
}

void fm_scan_session_refused(struct fm_scan_session *s, const char *why) {
    s->phase = FM_SCAN_IDLE;
    snprintf(s->status, sizeof(s->status),
             "The receiver would not tune to %.1f MHz: %.100s",
             s->wanted_hz / 1e6, why && why[0] ? why : "no reason given");
}

void fm_scan_session_stop(struct fm_scan_session *s) {
    if (!fm_scan_session_running(s))
        return;
    s->phase = FM_SCAN_IDLE;
    snprintf(s->status, sizeof(s->status), "Stopped; %d carrier%s found.",
             s->found_count, s->found_count == 1 ? "" : "s");
}

/* The median of what was measured, so a band with a dozen strong stations in it
   does not raise its own threshold out of reach of the weak ones, which a mean
   would. -1 when nothing was. */
static int find_floor(struct fm_scan_session *s) {
    float sorted[FM_SCAN_CHANNELS];
    int measured = 0, i, k;

    for (i = 0; i < FM_SCAN_CHANNELS; i++) {
        if (s->power[i] <= FM_SCAN_SENTINEL_DBFS)
            continue;
        for (k = measured++; k > 0 && sorted[k - 1] > s->power[i]; k--)
            sorted[k] = sorted[k - 1];
        sorted[k] = s->power[i];
    }
    if (measured == 0)
        return -1;
    s->floor_dbfs = sorted[measured / 2];
    return 0;
}

/*
 * One entry per carrier, not per channel over the threshold. An FM carrier is
 * 200 kHz wide on a 100 kHz raster, so a strong station puts its neighbours
 * over the floor too and a list built channel by channel has every station two
 * or three times.
 */
static void list_carriers(struct fm_scan_session *s) {
    int i;

    for (i = 0; i < FM_SCAN_CHANNELS; i++) {
        struct fm_found_station *f = s->found_count > 0
                                         ? &s->found[s->found_count - 1] : NULL;

        if (!fm_scan_is_carrier(s->power[i], s->floor_dbfs))
            continue;
        if (f && i - f->channel <= 2) {
            if (s->power[i] <= f->power_dbfs)
                continue;
        } else {
            if (s->found_count == FM_SCAN_MAX_FOUND)
                return;
            f = &s->found[s->found_count++];
            memset(f, 0, sizeof(*f));
        }
        f->channel = i;
        f->frequency_hz = fm_scan_channel_hz(i);
        f->power_dbfs = s->power[i];
    }
}

static void sweep_is_over(struct fm_scan_session *s,
                          struct fm_scan_event *out) {
    int measured = find_floor(s) == 0;

    if (measured)
        list_carriers(s);
    out->swept = measured;
    if (s->found_count == 0) {
        s->phase = FM_SCAN_IDLE;
        out->finished = 1;
        snprintf(s->status, sizeof(s->status), "%s",
                 measured ? "No carriers found."
                          : "The sweep measured nothing.");
        return;
    }
    snprintf(s->status, sizeof(s->status),
             "%d carrier%s over the floor; visiting each for %.1f s",
             s->found_count, s->found_count == 1 ? "" : "s",
             FM_SCAN_VISIT_SECONDS);
    s->phase = FM_SCAN_VISIT;
    s->entry = 0;
    want(s, s->found[0].frequency_hz, out);
}

/*
 * It ends on the loudest station and not back where it started. Every other
 * scan here puts back the tuning it borrowed, because the operator was
 * listening to something and asked a question about the band; this one is how a
 * station gets chosen.
 */
static void finish(struct fm_scan_session *s, struct fm_scan_event *out) {
    int rds = 0, stereo = 0, named = 0, best = 0, i;

    for (i = 0; i < s->found_count; i++) {
        const struct fm_found_station *f = &s->found[i];

        rds += f->heard.rds != 0;
        stereo += f->heard.stereo != 0;
        named += f->heard.ps[0] != '\0';
        if (f->power_dbfs > s->found[best].power_dbfs)
            best = i;
    }
    s->phase = FM_SCAN_IDLE;
    out->finished = 1;
    want(s, s->found[best].frequency_hz, out);
    snprintf(s->status, sizeof(s->status),
             "%d carrier%s, %d in stereo, %d carrying RDS, %d named. "
             "Listening to the strongest.", s->found_count,
             s->found_count == 1 ? "" : "s", stereo, rds, named);
}

/* On to the next that carries RDS and has not said its name. */
static void ask_for_a_name(struct fm_scan_session *s, int from,
                           struct fm_scan_event *out) {
    s->phase = FM_SCAN_NAME;
    for (s->entry = from; s->entry < s->found_count; s->entry++) {
        const struct fm_found_station *f = &s->found[s->entry];

        if (!f->heard.rds || f->heard.ps[0])
            continue;
        want(s, f->frequency_hz, out);
        snprintf(s->status, sizeof(s->status), "Reading the name at %.1f MHz",
                 f->frequency_hz / 1e6);
        return;
    }
    finish(s, out);
}

static void sweep_tick(struct fm_scan_session *s,
                       const struct fm_scan_block *block, double elapsed,
                       struct fm_scan_event *out) {
    if (!block || elapsed < FM_SCAN_STEP_SETTLE_SECONDS)
        return;
    /* While the step is open, so that it has every block it saw and not only
       its last. */
    if (elapsed < FM_SCAN_STEP_SETTLE_SECONDS + FM_SCAN_STEP_MEASURE_SECONDS) {
        sdr_dsp_channel_powers(block->spectrum, block->bins,
                               block->centre_hz - block->sample_rate / 2.0,
                               block->centre_hz + block->sample_rate / 2.0,
                               block->centre_hz - s->plan.accept_half_hz,
                               block->centre_hz + s->plan.accept_half_hz,
                               FM_BAND_LOWER_HZ, FM_CHANNEL_SPACING_HZ, 0,
                               FM_SCAN_CHANNELS - 1, s->power);
        return;
    }
    if (++s->step >= s->plan.step_count)
        sweep_is_over(s, out);
    else
        want(s, s->plan.first_center_hz + s->step * s->plan.step_hz, out);
}

void fm_scan_session_tick(struct fm_scan_session *s,
                          const struct fm_scan_block *block, double now,
                          struct fm_scan_event *out) {
    double elapsed = now - s->step_started;
    double length = FM_SCAN_VISIT_SETTLE_SECONDS +
                    (s->phase == FM_SCAN_VISIT ? FM_SCAN_VISIT_SECONDS
                                               : FM_SCAN_NAME_SECONDS);

    nothing(out);
    if (!fm_scan_session_running(s))
        return;
    if (s->phase == FM_SCAN_SWEEP) {
        sweep_tick(s, block, elapsed, out);
        return;
    }
    if (elapsed < FM_SCAN_VISIT_SETTLE_SECONDS)
        return;
    s->last = elapsed >= length;
    out->last = s->last;
    out->listen = s->last || block != NULL;
}

void fm_scan_session_heard(struct fm_scan_session *s,
                           const struct fm_scan_heard *heard, double now,
                           struct fm_scan_event *out) {
    struct fm_found_station *f;

    nothing(out);
    if (s->phase != FM_SCAN_VISIT && s->phase != FM_SCAN_NAME)
        return;
    /* A visit takes its time; a name is waited for only until it is heard. */
    if (!s->last && (s->phase == FM_SCAN_VISIT || !heard->ps[0]))
        return;
    f = &s->found[s->entry];
    out->done_with = s->entry;
    out->listened = now - s->step_started - FM_SCAN_VISIT_SETTLE_SECONDS;
    if (s->phase == FM_SCAN_NAME) {
        memcpy(f->heard.ps, heard->ps, sizeof(f->heard.ps));
        ask_for_a_name(s, s->entry + 1, out);
        return;
    }
    f->heard = *heard;
    if (++s->entry == s->found_count) {
        ask_for_a_name(s, 0, out);
        return;
    }
    f = &s->found[s->entry];
    want(s, f->frequency_hz, out);
    snprintf(s->status, sizeof(s->status), "Visiting %d of %d: %.1f MHz",
             s->entry + 1, s->found_count, f->frequency_hz / 1e6);
}
