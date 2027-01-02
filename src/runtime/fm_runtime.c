/*
 * FM's runtime: everything the per-block step does for this technology, with
 * nothing that draws and nothing that reads input.
 *
 * The discriminator and the RDS chain (`update_fm_flush`), the band scan and
 * its steps, tuning, and entering the view.
 */

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "core/hertz.h"
#include "runtime/app.h"
#include "runtime/debug_log.h"
#include "tech/fm_scan_session.h"
#include "runtime/runtime.h"
#include "core/sdr_dsp.h"
void view_fm_defaults(struct app *app) {
    memset(&app->fm, 0, sizeof(app->fm));
    rds_station_init(&app->fm.session.station);
}

/*
 * A block of samples into the FM chain: audio, the multiplex, the RDS
 * subcarrier and whatever bits fall out of it.
 *
 * `flush` is for the band scan, which leaves a carrier after less than a
 * second and would otherwise discard every partial chunk unread. See the
 * chunk length below.
 */
void update_fm_flush(struct app *app, double now, int flush) {
    static float multiplex[SAMPLE_BLOCK_PAIRS];
    struct fm_view *fm = &app->fm;
    size_t n;

    if (app->frame.pair_count < 2)
        return;
    /* The multiplex, which the sound, the charts and the decode all read. One
       discriminator pass for all three. */
    n = fm_discriminate_f(app->frame.i_samples, app->frame.q_samples, app->frame.pair_count,
                          multiplex, SAMPLE_BLOCK_PAIRS);
    if (n == 0)
        return;

    /*
     * The multiplex spectrum, a few times a second. It averages thirty-two
     * windows of a 2048-point transform, which is far more work than a frame
     * needs and produces a picture that does not change at frame rate anyway.
     *
     * It used to be gated on a "Show charts" toggle as well, which made a
     * *computation* answer to a question about what one reader happened to be
     * drawing. That was harmless while there was one reader and became a
     * silent hole the moment it was not: `fm_spectrum` (ticket 14's Phase 4)
     * published nothing at all under `server`, where nothing draws and the
     * toggle is therefore always off, so a browser's FM view would have had a
     * permanently empty chart with no error to explain it. Found by running
     * it, not by reading it.
     *
     * The gate is gone rather than widened, and the cost is why: measured at
     * **0.832 ms a call** on this machine, which is 1.27% of the 65.5 ms of
     * signal a block covers and, at the 0.25 s rate limit below, **0.33% of
     * one core**. There is no saving here worth a reader-specific condition.
     */
    if (now - fm->spectrum_at > 0.25) {
        double rate = (double)app->applied.sample_rate_hz;
        size_t want;

        /* Ask for the whole transform, then keep the part of it a multiplex
           actually occupies -- the bin width is only known afterwards. */
        fm->spectrum_bins = fm_multiplex_spectrum(multiplex, n, rate,
                                                  fm->spectrum,
                                                  FM_MPX_SPECTRUM_BINS,
                                                  &fm->spectrum_bin_hz);
        if (fm->spectrum_bin_hz > 0.0) {
            want = (size_t)(FM_MPX_SPECTRUM_TOP_HZ / fm->spectrum_bin_hz);
            if (want > 0 && want < fm->spectrum_bins)
                fm->spectrum_bins = want;
        }
        fm->spectrum_at = now;

        /*
         * And the sound's own spectrum. The multiplex chart shows this band
         * too, at its left edge, but not as it is heard: de-emphasis has not
         * been applied there and the pilot has not been taken out, and both
         * of those are most of the difference between what is transmitted and
         * what comes out of a speaker.
         *
         * It used to keep the `analysis_mode` gate while the window was its
         * only reader. The browser's FM charts are a second reader -- and in
         * `web` mode `analysis_mode` is always false, so the gate was the same
         * silent hole `fm_spectrum` had, a chart permanently empty with no
         * error. The gate is gone for the same reason and at the same cost:
         * one `fm_multiplex_spectrum` over the audio trace, fewer samples than
         * the multiplex above, already inside the 0.25 s cadence. It still has
         * nothing to measure until the audio path has produced a trace.
         */
        if (fm->audio_trace_count > 0) {
            fm->audio_spectrum_bins =
                fm_multiplex_spectrum(fm->audio_trace, fm->audio_trace_count,
                                      fm_audio_rate(&fm->audio),
                                      fm->audio_spectrum,
                                      FM_MPX_SPECTRUM_BINS,
                                      &fm->audio_spectrum_bin_hz);
            if (fm->audio_spectrum_bin_hz > 0.0) {
                size_t want = (size_t)(16000.0 / fm->audio_spectrum_bin_hz);
                if (want > 0 && want < fm->audio_spectrum_bins)
                    fm->audio_spectrum_bins = want;
            }
        }
    }

    /*
     * The sound, from the same multiplex the decode reads. One block in is
     * one block of audio out, so the ring neither fills nor empties except
     * when a block is dropped.
     */
    {
        static int16_t pcm[FM_AUDIO_RING];
        int16_t *frames = fm->block_audio;
        size_t made, k;

        /* The path is built once and kept, so the charts have something to
           draw before anything is played and the level follower is already
           settled when Play is pressed. */
        if (fm->audio.decimate < 1 ||
            fm->audio.sample_rate != (double)app->applied.sample_rate_hz)
            fm_audio_init(&fm->audio, (double)app->applied.sample_rate_hz);

        /* One pass gives both: the sum signal for the charts and the two
           channels for the card. */
        made = fm_audio_decode(&fm->audio, multiplex, n, pcm, frames,
                               FM_AUDIO_RING);
        fm->block_audio_frames = made;

        /* The tail of it, as floats, for the charts. */
        if (made > 0) {
            size_t keep = made > FM_AUDIO_TRACE ? FM_AUDIO_TRACE : made;
            for (k = 0; k < keep; k++)
                fm->audio_trace[k] = (float)pcm[made - keep + k] / 32768.0f;
            fm->audio_trace_count = keep;
        }
    }

    /*
     * And the decode, which is all `fm_session.h`'s: one chunk at a time, a
     * timing search and an axis over each, its bits appended and the baseband
     * it came from discarded. Nothing is decoded twice and nothing straddles
     * two estimates.
     */
    {
        struct fm_session_event event;

        fm_session_feed(&fm->session, multiplex, n,
                        (double)app->applied.sample_rate_hz, now, flush, &event);
        if (event.groups_advanced) {
            debug_log_write("fm-rds", "pi 0x%04X ps \"%s\" groups %ld",
                            fm->session.station.pi, fm->session.station.ps,
                            fm->session.groups_total);
        }
        /* The timing search's sixteen offsets, for the chart that shows how
           clearly the winning one won. Computed always rather than under
           `analysis_mode`, so the browser's FM charts (a second reader) are
           not left an empty array in `web` mode where the toggle is always
           off -- the same reasoning as the audio spectrum above. */
        if (fm->session.bb_count > 0)
            fm_rds_timing_scores(fm->session.bb_i, fm->session.bb_q,
                                 fm_rds_chunk_length(fm->session.bb_count, 1),
                                 fm->timing_energy);
    }
}

/*
 * Entering the view puts the receiver in the band.
 *
 * Without this the FM view opens on whatever the last screen was pointed at
 * -- 1090 MHz by default, which is ADS-B -- so the waterfall shows a megahertz
 * of nothing, the panels report no pilot, and the frequency field says 89.6
 * while the receiver is nine hundred megahertz away.
 *
 * Only when it is outside band II, so switching away and back does not throw
 * away a station the operator tuned by hand.
 */
void enter_fm(struct app *app, double now) {
    (void)now;
    app->fm.scan_cut_short = 0;
    if (!app->receiver_mode)
        return;
    /*
     * Only when there is nothing to show and nowhere to listen.
     *
     * Not the first time only: switching tabs away and back would otherwise
     * throw away both the list and whichever station was being listened to,
     * and start half a minute of tuning nobody asked for. And not when the
     * receiver is already in band II, which is how arriving from the survey's
     * Inspect works -- it has tuned to a station the reader picked, and
     * walking the whole band before playing it would answer a question they
     * did not ask.
     */
    if (app->fm.scan.found_count > 0 ||
        fm_scan_session_running(&app->fm.scan))
        return;
    if ((double)app->applied.frequency_hz >= FM_BAND_LOWER_HZ &&
        (double)app->applied.frequency_hz <= FM_BAND_UPPER_HZ)
        return;
    fm_scan_begin(app);
}

/* Nothing heard so far is of the station the receiver is on now. */
static void new_station(struct app *app) {
    app->fm.session.soft_count = 0;
    app->fm.session.bit_count = 0;
    app->fm.session.bb_consumed = 0;
    app->fm.session.bb_count = 0;
    app->fm.session.front_rate = 0;
    app->fm.session.blocks_seen = 0;
    app->fm.session.groups_total = 0;
    rds_station_init(&app->fm.session.station);
    /*
     * The audio path too, and its pilot with it.
     *
     * It was left running across a retune because its rate had not changed,
     * so the loop arrived at each new station already locked to the last
     * one's pilot -- which during a band scan means every carrier inherits
     * its predecessor's verdict, and the first stereo station makes the rest
     * of the band look stereo.
     */
    fm_audio_init(&app->fm.audio, (double)app->applied.sample_rate_hz);
}

/*
 * Retune, and start the decode again from nothing.
 *
 * Everything in the view describes one carrier: the pilot the loop is tracking,
 * the bits in the window, the station assembled from them. Carrying any of it
 * across a retune would put the last station's name over the new one's signal
 * for as long as the window took to empty.
 */
int fm_tune(struct app *app, double hz) {
    if (retune_receiver(app, hertz_of(hz), app->applied.ppm) < 0)
        return -1;
    new_station(app);
    return 0;
}

static int fm_scanning(const struct app *app) {
    return fm_scan_session_running(&app->fm.scan);
}

void update_fm(struct app *app, double now) {
    update_fm_flush(app, now, 0);
}

/* Where the scan wants the receiver, or the end of it. */
static void scan_obey(struct app *app, const struct fm_scan_event *ev) {
    struct fm_scan_session *scan = &app->fm.scan;
    double arrived;

    if (ev->retune_hz > 0.0) {
        if (receiver_walk(app, &app->fm.scan_token,
                          hertz_of(ev->retune_hz), 0,
                          &arrived) < 0) {
            fm_scan_session_refused(scan, app->receiver_error);
            receiver_return(app, &app->fm.scan_token);
            debug_log_write("fm-scan", "ended, %d found: %s",
                            scan->found_count, scan->status);
            return;
        }
        new_station(app);
        fm_scan_session_tuned(scan, arrived);
    }
    if (!ev->finished)
        return;
    /* On the station it chose, or back where it was with none to choose. */
    if (ev->retune_hz > 0.0)
        receiver_commit(app, &app->fm.scan_token);
    else
        receiver_return(app, &app->fm.scan_token);
    debug_log_write("fm-scan", "done, %s Tuned %.1f MHz", scan->status,
                    app->applied.frequency_hz / 1e6);
}

int fm_scan_begin(struct app *app) {
    struct fm_scan_session *scan = &app->fm.scan;
    struct fm_scan_event ev;

    if (fm_scan_session_running(scan))
        return 0;
    if (!app->receiver_mode) {
        snprintf(scan->status, sizeof(scan->status),
                 "A band scan needs a live receiver.");
        return -1;
    }
    /* One that could not give the receiver back still has its claim. */
    if (!receiver_lease_token_active(&app->fm.scan_token) &&
        receiver_borrow(app, &app->fm.scan_token, fm_scanning) < 0) {
        snprintf(scan->status, sizeof(scan->status), "%.150s",
                 app->receiver_error);
        return -1;
    }
    if (fm_scan_session_begin(scan, (double)app->applied.sample_rate_hz,
                              &ev) < 0) {
        receiver_return(app, &app->fm.scan_token);
        return -1;
    }
    debug_log_write("fm-scan", "begin, %d steps", scan->plan.step_count);
    scan_obey(app, &ev);
    return fm_scanning(app) ? 0 : -1;
}

void fm_scan_stop(struct app *app) {
    if (!fm_scanning(app))
        return;
    fm_scan_session_stop(&app->fm.scan);
    receiver_return(app, &app->fm.scan_token);
    debug_log_write("fm-scan", "stopped, %d found", app->fm.scan.found_count);
}

/* What a scan had found by then goes as well, so that coming back to the view
   begins another rather than showing part of a band. */
void leave_fm(struct app *app) {
    if (fm_scanning(app)) {
        fm_scan_stop(app);
        fm_scan_session_clear(&app->fm.scan);
        app->fm.scan_cut_short = 1;
    }
    /* Again, for one that ended and could not give it back. */
    receiver_return(app, &app->fm.scan_token);
}

/* The funnel, and not the verdict alone: which stage stops is the diagnosis. A
   visit that reads no RDS because the pilot never locked is a different fault
   from one that had symbols and never synchronised. */
static void log_visit(const struct app *app, const struct fm_found_station *f) {
    const struct fm_session *s = &app->fm.session;

    debug_log_write("fm-scan",
                    "%.1f MHz %s bb %zu consumed %zu bits %zu "
                    "soft %ld matched %ld groups %ld pi 0x%04X",
                    f->frequency_hz / 1e6,
                    f->heard.stereo ? "stereo" : "mono", s->bb_count,
                    s->bb_consumed, s->bit_count, s->station.funnel.bits,
                    s->station.funnel.blocks_matched, s->station.funnel.groups,
                    f->heard.pi);
}

/* One block into the chain, and what the station has said by then. */
static struct fm_scan_heard hear(struct app *app, double now, int last) {
    const struct rds_station *s = &app->fm.session.station;
    struct fm_scan_heard heard = { 0 };

    /* A visit is shorter than a chunk of the decode, so at its last block what
       is there is decoded, or no station would be found to carry RDS. */
    update_fm_flush(app, now, last);
    heard.stereo = fm_audio_is_stereo(&app->fm.audio);
    heard.rds = s->funnel.groups > 0;
    heard.pi_valid = s->pi_valid;
    heard.pi = s->pi;
    if (s->ps_valid)
        snprintf(heard.ps, sizeof(heard.ps), "%s", s->ps);
    return heard;
}

void update_fm_scan(struct app *app, double now, int have_block) {
    struct fm_scan_session *scan = &app->fm.scan;
    struct fm_scan_block block;
    struct fm_scan_event ev;

    if (!fm_scanning(app))
        return;
    block.spectrum = app->frame.spectrum_average;
    block.bins = SDR_DSP_FFT_SIZE;
    block.centre_hz = (double)app->applied.frequency_hz;
    block.sample_rate = (double)app->applied.sample_rate_hz;
    fm_scan_session_tick(scan, have_block ? &block : NULL, now, &ev);
    if (ev.swept)
        debug_log_write("fm-scan", "swept, %d carriers, floor %.1f dBFS",
                        scan->found_count, scan->floor_dbfs);
    if (ev.listen) {
        int naming = scan->phase == FM_SCAN_NAME;
        struct fm_scan_heard heard = hear(app, now, ev.last);

        fm_scan_session_heard(scan, &heard, now, &ev);
        if (ev.done_with >= 0) {
            const struct fm_found_station *f = &scan->found[ev.done_with];

            if (!naming)
                log_visit(app, f);
            else if (f->heard.ps[0])
                debug_log_write("fm-scan", "%.1f MHz named \"%s\" after %.1f s",
                                f->frequency_hz / 1e6, f->heard.ps,
                                ev.listened);
            else
                debug_log_write("fm-scan", "%.1f MHz unnamed after %.1f s",
                                f->frequency_hz / 1e6, ev.listened);
        }
    }
    scan_obey(app, &ev);
}
