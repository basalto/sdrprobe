/*
 * The survey's per-block step, out of the view that draws it.
 *
 * `survey_session.{c,h}` is the machine and already touches neither the
 * receiver nor a file; this is the adapter around it -- turning its events
 * into retunes, history saves and the lines a scripted watch prints -- which
 * `frame_advance()` calls on every path.
 *
 * Selecting a candidate and obeying an event are things a command does too, so
 * they live with the step rather than beside the drawing.
 *
 * `update_survey()` is called *every frame* with `spectrum_updated` as a
 * parameter rather than gated on it, and that is load-bearing: a look counts
 * blocks, because counting frames gave the confirmation pass six looks in a
 * tenth of a second, while a step counts time.
 */

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "runtime/app.h"
#include "runtime/debug_log.h"
#include "runtime/installation.h"
#include "runtime/runtime.h"
#include "runtime/survey_session.h"
#include "runtime/options.h"
#include "runtime/survey_record.h"
#include "runtime/survey_store.h"
#include "runtime/site_history.h"
#include "runtime/config.h"

/*
 * What one block looks like to the session: samples, a spectrum, and the
 * facts about the container they came out of. No `struct app` past this
 * point, which is what lets a check drive the same machine (ADR-0012).
 */
/*
 * The four facts a candidate needs, read out of `struct app` once here rather
 * than by every caller that builds a `struct survey_record` or a view model
 * of its own -- `survey_report.c` and this file are the two.
 *
 * Declared in runtime.h: a survey record's tuning is not only this view
 * model's business.
 */
struct reading_clock survey_reading_clock(const struct app *app) {
    struct reading_clock clock = { 0.0, 0.0 };
    double calibrated = 0.0;

    if (!app)
        return clock;
    if (installation_ppm(&app->installation, &calibrated))
        clock.crystal_ppm = calibrated;
    clock.applied_ppm = app->applied.ppm;
    return clock;
}

void survey_tuning_from(struct survey_record_tuning *out,
                        const struct app *app) {
    memset(out, 0, sizeof(*out));
    out->centre_hz = (double)app->applied.frequency_hz;
    out->sample_rate_hz = (double)app->applied.sample_rate_hz;
    out->reference_clock_hz = app->device.reference_clock_hz;
    out->tuner_lower_hz = app->device.tune_lower_hz;
    out->tuner_upper_hz = app->device.tune_upper_hz;
    out->remove_dc = app->remove_dc;
    out->clock = survey_reading_clock(app);
}

struct survey_block survey_block_of(struct app *app) {
    struct survey_block b;

    memset(&b, 0, sizeof(b));
    b.i_samples = app->frame.i_samples;
    b.q_samples = app->frame.q_samples;
    b.pair_count = app->frame.pair_count;
    b.spectrum = app->frame.spectrum_average;
    b.scratch = app->frame.magnitude_sorted;
    b.centre_hz = (double)app->applied.frequency_hz;
    b.sample_rate = (double)app->applied.sample_rate_hz;
    b.reference_clock_hz = app->device.reference_clock_hz;
    b.clock = survey_reading_clock(app);
    b.remove_dc = app->remove_dc;
    b.full_scale = app->device.full_scale;
    return b;
}

/* A watch never ends, so a drift re-check has to fit between two of its
   sweeps; `update_survey()` waits meanwhile. */
static int survey_walking(const struct app *app) {
    const struct survey_session *ss = &app->survey.session;

    return (survey_session_sweeping(ss) &&
            !survey_session_between_sweeps(ss)) ||
           survey_session_confirming(ss) || survey_session_measuring(ss);
}

/*
 * `now` is the caller's clock (`frame_advance.h`'s own rule), threaded through
 * from here down to `survey_obey()`, `survey_select()`,
 * `survey_confirm_if_asked()` and `survey_start()`.
 */
void survey_obey(struct app *app,
                        const struct survey_session_event *event,
                        double now) {
    struct survey_view *s = &app->survey;
    struct survey_session *ss = &s->session;

    if (event->target_finished > 0) {
        struct survey_confirm_target *tgt = &ss->confirm.target[event->target_finished - 1];
        debug_log_write("survey-confirm", "target %d/%d %.6f MHz: hits %d/%d, verdict %d",
                        event->target_finished, ss->confirm.count,
                        tgt->hz / 1e6, tgt->hits, tgt->looks, tgt->verdict);
        if (s->confirm_printed)
            survey_print_confirm_target(tgt);
    }
    if (event->history_dirty && ss->history_loaded)
        installation_history_save(&app->installation, &ss->history);
    if (event->watch_swept && app->options.survey_watch > 0) {
        /* A watch started from the command line has nobody reading the
           status line. */
        printf("watch sweep %d carriers %d appeared %d quiet %d\n",
               ss->watch_sweeps, ss->watch_carriers, ss->watch_appeared,
               ss->watch_lost);
        fflush(stdout);
    }
    if (event->watch_finished && app->options.survey_watch > 0) {
        printf("watch-summary sweeps %d appeared %d quiet %d\n",
               ss->watch_sweeps, ss->watch_total_appeared,
               ss->watch_total_lost);
        fflush(stdout);
    }
    if (event->confirm_finished) {
        if (s->confirm_printed) {
            survey_print_confirm_summary(ss);
            s->confirm_printed = 0;
        }
        /* Inside out: returning the pass's claim puts the receiver back on the
           sweep's tuning, which is where it belongs -- not on whatever was on
           screen before the survey opened. The view keeps its own claim. */
        receiver_return(app, &s->confirm_lease_token);
    }
    if (event->marks_stale)
        survey_history_refresh(app);
    if (event->retune_hz) {
        /* Borrowed on the way in when nothing holds it yet: a confirmation
           pass nests inside the survey's own claim, and the sweep's claim is
           the one the view keeps for as long as it is up. */
        int failed;

        if (survey_session_confirming(ss)) {
            failed = receiver_lease_token_active(&s->confirm_lease_token)
                         ? retune_receiver(app, event->retune_hz,
                                           app->applied.ppm) < 0
                         : receiver_borrow_at(app, &s->confirm_lease_token,
                                              survey_walking, event->retune_hz,
                                              0) < 0;
        } else {
            failed = retune_receiver(app, event->retune_hz,
                                     app->applied.ppm) < 0;
        }
        if (!failed) {
            s->heard_ppm = app->applied.ppm;
            /* The settle starts when the tuner moved, not when it was asked
               to: a retune costs about a tenth of a second, which is the
               whole of the settle. */
            survey_session_retuned(ss, now);
        } else {
            struct survey_session_event refusal;

            survey_session_retune_failed(ss, (double)event->retune_hz,
                                         &refusal);
            if (refusal.confirm_finished) {
                if (s->confirm_printed) {
                    survey_print_confirm_summary(ss);
                    s->confirm_printed = 0;
                }
                receiver_return(app, &s->confirm_lease_token);
            } else if (refusal.release_receiver) {
                receiver_restore_held(app, &s->lease_token);
            }
        }
    } else if (event->release_receiver && !event->confirm_finished &&
               !survey_session_confirming(ss)) {
        /* Back where the operator was, until they pick a candidate -- and
           still holding the receiver, because this view keeps the right to
           sweep again. */
        receiver_restore_held(app, &s->lease_token);
    }
}

/*
 * A sweep asked for on the command line asks again by itself, which is the
 * only way the pass is reachable without somebody to click it (ADR-0012).
 *
 * At the end of the sweep, and this used to be inside the peak finder where it
 * looked equivalent and was not: that runs on every block of every dwell, so
 * the trigger fired on the first block of the first step, with seven bins of
 * eight thousand measured and nothing yet to call new. It found no targets,
 * cleared the flag -- once, deliberately, so a second sweep is not a repeat --
 * and the pass never ran again. `--survey-confirm` was accepted and did
 * nothing for the rest of the run, which is what a transcript in
 * .scratch/phantom-candidates/ shows and nobody could read from it.
 */
void survey_confirm_if_asked(struct app *app, double now) {
    struct survey_view *s = &app->survey;
    struct survey_session_event event;

    if (!app->options.survey_confirm ||
        survey_session_confirming(&s->session))
        return;
    app->options.survey_confirm = 0;
    if (survey_session_confirm_changes(&s->session, now, &event) > 0) {
        s->confirm_printed = 1;
        survey_print_confirm_header();
        survey_obey(app, &event, now);
    } else {
        const char *why = survey_session_nothing_to_ask(&s->session);

        fprintf(stderr, "%s\n", why ? why : "Could not ask again.");
    }
}

/*
 * The nth strongest candidate, counting from one, or -1.
 *
 * By power rather than by frequency: a script asking for "the strongest" and
 * getting whatever happens to be lowest in the band is asking a different
 * question. Kept next to the walk it shares an ordering idea with.
 */
int survey_strongest(const struct survey_view *s, int rank) {
    int taken[SURVEY_MAX_PEAKS];
    int i, r, best = -1;

    if (rank < 1 || s->session.peak_count <= 0)
        return -1;
    for (i = 0; i < s->session.peak_count; i++)
        taken[i] = 0;
    for (r = 0; r < rank; r++) {
        best = -1;
        for (i = 0; i < s->session.peak_count; i++) {
            if (taken[i])
                continue;
            if (best < 0 ||
                s->session.peaks[i].power_dbfs >
                    s->session.peaks[best].power_dbfs)
                best = i;
        }
        if (best < 0)
            return -1;
        taken[best] = 1;
    }
    return best;
}

void survey_select(struct app *app, int index, double now) {
    struct survey_view *s = &app->survey;
    struct survey_session *ss = &s->session;
    struct survey_session_event event;
    double hz;

    if (index < 0 || index >= ss->peak_count)
        return;
    s->selected = index;
    hz = survey_bin_hz(s, ss->peaks[index].index);
    if (!app->receiver_mode) {
        /* The measurement goes, the sweep stays: the candidates are what the
           sweep found, and a click cannot empty the list it was a click in. */
        survey_session_forget_measurement(ss);
        snprintf(ss->status, sizeof(ss->status),
                 "%.4f MHz selected; measuring needs a live receiver.",
                 hz / 1e6);
        return;
    }
    survey_session_measure(ss, hz, now, &event);
    survey_obey(app, &event, now);
}

void survey_start_over(struct app *app, double now) {
    struct survey_view *s = &app->survey;
    struct survey_session *ss = &s->session;
    struct survey_session_event event;
    char said[sizeof(ss->status)];
    int paused = app->cal.open;

    s->restart_due = paused;
    if (survey_session_confirming(ss) || survey_session_measuring(ss)) {
        if (paused)
            return;
        if (survey_session_confirming(ss)) {
            survey_session_confirm_abandon(ss, &event);
        } else {
            /* Why it started over is worth more than "Measuring" again. */
            memcpy(said, ss->status, sizeof(said));
            survey_session_measure(ss, ss->measure_expected_hz, now, &event);
            memcpy(ss->status, said, sizeof(said));
        }
    } else if (survey_session_restart(ss, now, &event) == 0) {
        s->selected = -1;
        if (paused)
            event.retune_hz = 0;
    } else {
        return;
    }
    survey_obey(app, &event, now);
}

void update_survey(struct app *app, double now, int spectrum_updated) {
    struct survey_view *s = &app->survey;
    struct survey_session *ss = &s->session;
    struct survey_block block = survey_block_of(app);
    struct survey_session_event event;
    int was_sweeping = survey_session_sweeping(ss);
    int busy = was_sweeping || survey_session_confirming(ss) ||
               survey_session_measuring(ss);

    /* Lent to a drift re-check between two sweeps of a watch: these blocks are
       the calibration channel's, and the step's settle starts when the
       receiver is back. */
    if (app->cal.drift_phase != DRIFT_IDLE) {
        s->lent = 1;
        return;
    }
    if (s->lent) {
        s->lent = 0;
        survey_session_retuned(ss, now);
    }
    /* Whoever moved the correction: Apply, a claim, a change of site. */
    if (busy && (s->restart_due || (app->receiver_mode &&
                                    s->heard_ppm != app->applied.ppm))) {
        if (!s->restart_due)
            snprintf(ss->status, sizeof(ss->status),
                     "The correction changed to %+g PPM, so this started "
                     "again.", app->applied.ppm);
        survey_start_over(app, now);
        return;
    }
    s->restart_due = 0;
    survey_session_tick(ss, &block, spectrum_updated, now, &event);
    if (was_sweeping && event.sweep_finished) {
        debug_log_write("survey", "sweep done, %d peaks", ss->peak_count);
        survey_confirm_if_asked(app, now);
    }
    survey_obey(app, &event, now);
    /*
     * And a script may ask for a candidate to be selected and measured.
     *
     * The detail panel and its Inspect button only exist once one has been,
     * so without this there is no way to photograph that screen -- and it is
     * a screen this program has twice shipped broken (CLAUDE.md). Not while a
     * confirmation pass is running: it has the receiver, and selecting would
     * retune it out from under the pass.
     */
    if (event.sweep_finished && app->options.survey_select > 0 &&
        !survey_session_confirming(ss)) {
        int rank = app->options.survey_select;
        int best = survey_strongest(s, rank);
        app->options.survey_select = 0;
        if (best >= 0)
            survey_select(app, best, now);
    }
}

/*
 * Print what a confirmation pass settled, for a pass nobody is watching.
 *
 * A pass started from the command line has no status line and no panel, and a
 * verdict nobody can read is a verdict that may as well not have been reached
 * (ADR-0012). The same two records the headless sweep writes, through the same
 * spellings -- docs/band-surveys.md is the format.
 */
void survey_print_confirm_target(const struct survey_confirm_target *target) {
    char flags[SURVEY_FLAG_TEXT_MAX];

    /*
     * **Both frequencies**: the one the sweep asked about, which keys the row
     * and matches the `candidate` rows above it, and the one the pass
     * measured, which is what the flags are about. They can be tens of
     * kilohertz apart and used to be indistinguishable
     * (`.scratch/reading-origin/issues/03-*`).
     *
     * Appended rather than inserted, so every existing field keeps its
     * position and a reader of field three still finds the verdict -- this is
     * not a format change under ADR-0016, it is a wider row.
     */
    printf("confirm %.0f %s %s %.1f %d/%d %.0f %s %.0f\n", target->hz,
           target->claim == SURVEY_CLAIM_MISSING ? "missing" : "new",
           survey_verdict_name(target->verdict),
           (double)target->prominence_db, target->hits, target->looks,
           target->bandwidth_hz,
           survey_flag_text(target->suspicion, flags, sizeof(flags)),
           target->measured_hz);
    if (!target->kind_measured)
        return;
    printf("kind %.0f %s %.1f %.3f %.3f %s %.4f\n", target->hz,
           signal_verdict_name(signal_carrier_verdict(&target->carrier)),
           target->carrier.carrier_over_noise_db,
           target->carrier.carrier_power_fraction,
           target->envelope.found ? target->envelope.variation : -1.0,
           survey_burst_name(target->bursts.verdict),
           target->bursts.occupancy);
}

void survey_print_confirm_header(void) {
    printf("# confirm <frequency_hz> <claim> <verdict> <prominence_db> "
           "<hits>/<looks> <bandwidth_hz> <flags|-> <measured_hz|0>\n");
    printf("# kind <frequency_hz> <carrier> <over_noise_db> <standing_share> "
           "<envelope> <bursts> <occupancy>\n");
}

void survey_print_confirm_summary(const struct survey_session *ss) {
    printf("confirm-summary asked %d confirmed %d intermittent %d refuted "
           "%d\n", ss->confirm.count, ss->confirm.confirmed,
           ss->confirm.intermittent, ss->confirm.refuted);
    fflush(stdout);
}

/* The frequency at the middle of a survey bin. Bins span what was swept, so
   before a sweep the range's low edge is the honest answer. */
double survey_bin_hz(const struct survey_view *s, int bin) {
    const struct survey_session *ss = &s->session;

    if (ss->bins <= 0)
        return ss->lower_hz;
    return ss->lower_hz + (ss->upper_hz - ss->lower_hz) *
                              ((double)bin + 0.5) / (double)ss->bins;
}

/*
 * Entering and leaving the survey tab, and the three it stands on.
 *
 * `set_tab()` calls both, and `set_tab()` is application layer -- it is in
 * `app_runtime.c` with the rest of it (ticket 04), so a pair defined beside
 * the drawing is a server that will not link. Neither draws anything: one
 * loads the installation, borrows the receiver and starts a sweep a command
 * line asked for; the other stops the sweep and gives the lease back, inside
 * out.
 *
 * `survey_start`, `survey_clear` and `survey_reset_view` were `static` and are
 * declared in `runtime.h` now, because the view's own buttons still call them -- clicking Sweep and
 * arriving on the tab with `--survey-range` are the same act.
 */
/* What the drawing forgets when the measurements under it are replaced. */
void survey_clear(struct survey_view *s) {
    survey_session_clear(&s->session);
    s->selected = -1;
}

int survey_start(struct app *app, double now) {
    struct survey_view *s = &app->survey;
    struct survey_session *ss = &s->session;
    struct survey_session_event event;
    uint32_t from_hz;
    uint32_t to_hz;
    double dwell;

    if (!app->receiver_mode) {
        snprintf(ss->status, sizeof(ss->status),
                 "A sweep needs a live receiver: a capture holds one tuning.");
        return -1;
    }
    if (parse_frequency(s->from, &from_hz) < 0 ||
        parse_frequency(s->to, &to_hz) < 0) {
        snprintf(ss->status, sizeof(ss->status),
                 "Use Hz or a K/M/G value, for example 88M");
        return -1;
    }
    if (parse_seconds(s->dwell, &dwell) < 0) {
        snprintf(ss->status, sizeof(ss->status),
                 "Dwell must be between %.2f and %.0f seconds.",
                 SURVEY_DWELL_MIN, SURVEY_DWELL_MAX);
        return -1;
    }

    if (survey_session_sweep(ss, (double)from_hz, (double)to_hz,
                             (double)app->applied.sample_rate_hz, dwell,
                             now, &event) != SURVEY_PLAN_OK)
        return -1;
    /*
     * A watch asked for on the command line arms itself, which is the only
     * way it is reachable without somebody to click it (ADR-0012). Armed
     * before the sweep runs rather than after: the sweep's last block is what
     * folds it into the history, and it only does that while watching.
     */
    if (app->options.survey_watch > 0 && ss->watch_sweeps == 0 &&
        app->config.site[0]) {
        struct survey_session_event armed;

        survey_session_watch(ss, 1, app->options.survey_watch, now,
                             &armed);
    }
    /* The drawing follows the range that is about to be swept. */
    survey_clear(s);
    view_survey_enter(app, now);
    survey_obey(app, &event, now);
    return survey_session_sweeping(ss) ? 0 : -1;
}

/* Remember the tuning to come back to: a sweep walks the receiver away from
   wherever the operator had it, and leaving the view should not strand them
   at 1766 MHz. */
void view_survey_enter(struct app *app, double now) {
    struct survey_view *s = &app->survey;

    survey_load_installation(app);
    survey_history_refresh(app);

    /* Re-entering a view that never gave the receiver back keeps the claim it
       already has: where the operator had it has not changed. */
    if (!receiver_lease_token_active(&s->lease_token))
        receiver_borrow(app, &s->lease_token, survey_walking);
    /* A range given on the command line arrives here, and sweeps without
       being asked twice: someone who typed it has already asked. */
    if (app->options.survey_seen && !survey_session_sweeping(&s->session)) {
        survey_format_hz(s->from, sizeof(s->from), app->options.survey_from_hz);
        survey_format_hz(s->to, sizeof(s->to), app->options.survey_to_hz);
        if (app->options.survey_dwell_seconds > 0.0) {
            snprintf(s->dwell, sizeof(s->dwell), "%.2f",
                     app->options.survey_dwell_seconds);
        }
        app->options.survey_seen = 0;   /* only the first entry */
        survey_start(app, now);
    }
}

void view_survey_leave(struct app *app) {
    struct survey_view *s = &app->survey;

    survey_session_stop(&s->session, NULL);
    /* Inside out: a confirmation pass borrows from this view, and the lease
       refuses to let this view return while the pass still holds it. */
    receiver_return(app, &s->confirm_lease_token);
    receiver_return(app, &s->lease_token);
}

/* Back into the spelling the field takes, so a range given on the command
   line reads the way someone would have typed it. */
void survey_format_hz(char *text, size_t size, uint32_t hz) {
    if (hz % 1000000U == 0)
        snprintf(text, size, "%uM", hz / 1000000U);
    else if (hz % 1000U == 0)
        snprintf(text, size, "%uK", hz / 1000U);
    else
        snprintf(text, size, "%u", hz);
}

/* The survey's starting numbers, set by `main()` before any window
   exists. See view_scope_defaults() for the reasoning. */
void view_survey_defaults(struct app *app) {
    struct survey_view *s = &app->survey;

    survey_session_reset(&s->session);
    /* The tuner's full span, which is what an operator asking "what is out
       there" means. R820T limits; another tuner simply refuses to tune part of
       it, and the sweep reports the steps it could not take. */
    snprintf(s->from, sizeof(s->from), "24M");
    snprintf(s->to, sizeof(s->to), "1766M");
    snprintf(s->dwell, sizeof(s->dwell), "%.2f", SURVEY_DWELL_DEFAULT);
    survey_load_installation(app);
    s->selected = -1;
    snprintf(s->session.status, sizeof(s->session.status),
             "Set a range and press Sweep. The whole tuner takes a few minutes;"
             " a band takes seconds.");
}

/* The hour of the day, for the clock the history keeps. */
static int survey_hour_of_day(void) {
    time_t now = time(NULL);
    struct tm local;

    localtime_r(&now, &local);
    return local.tm_hour;
}

/*
 * Write the sweep down, so the next one has something to be compared with.
 *
 * The browser's `survey save` and a scripted `--survey-save` reach the one
 * copy (ADR-0012).
 *
 * The spectrum is only handed over when the whole survey came from one tuning;
 * across a swept range it belongs to whichever step happened to be last, and a
 * bandwidth measured out of it would be a number about the wrong signal --
 * which is survey_session_spectrum()'s own refusal, and the reason both
 * adapters go through survey_candidates_from().
 */
void survey_save_sweep(struct app *app) {
    struct survey_view *s = &app->survey;
    struct survey_session *ss = &s->session;
    static struct survey_record record;   /* ~38 KB; not a stack object */
    struct survey_record_input in;
    char path[256];

    if (ss->peak_count <= 0) {
        snprintf(ss->status, sizeof(ss->status),
                 "Nothing to save yet: sweep first.");
        return;
    }
    if (!s->site[0]) {
        /* Refused rather than saved as unknown. Two sweeps with no site
           compare as the same place, which is the one way this archive can
           mislead instead of merely disappoint. */
        snprintf(ss->status, sizeof(ss->status),
                 "Name the site first -- a sweep without one cannot be "
                 "compared with another.");
        return;
    }
    /*
     * The record first, then the file. Everything the writer needs is decided
     * here, from facts this view already has, and the headless save builds the
     * same record from its own -- which is what stops the two describing one
     * sweep differently.
     */
    memset(&in, 0, sizeof(in));
    survey_tuning_from(&in.tuning, app);
    in.plan = &ss->plan;
    in.dwell_seconds = ss->dwell_seconds;
    survey_record_setup_from(&in.setup, &app->installation,
                             app->applied_gain_tenths, app->device.gain_unit);
    in.recorded_at = survey_record_now();
    in.peaks = ss->peaks;
    in.peak_count = ss->peak_count;
    in.spectrum = survey_session_spectrum(ss);
    in.scratch = app->frame.magnitude_sorted;
    in.carriers = ss->carriers;
    in.carrier_count = ss->carrier_count;
    in.targets = ss->confirm.target;
    in.target_count = ss->confirm.count;
    if (survey_record_build(&record, &in) < 0) {
        snprintf(ss->status, sizeof(ss->status),
                 "Could not form the survey to save.");
        return;
    }
    /*
     * The archive and the memory are written together. If they drift apart --
     * a sweep in surveys/ that the history never saw -- the marks start
     * calling known signals new, which is worse than having no memory at all.
     */
    {
        double hz[SURVEY_CARRIER_MAX];
        float level[SURVEY_CARRIER_MAX], prom[SURVEY_CARRIER_MAX];
        struct site_history history;
        int i;
        /* Carriers, not candidates. The site remembers signals; a candidate
           is one maximum of one, and a station with four would arrive as four
           things to be surprised by next time. */
        for (i = 0; i < ss->carrier_count; i++) {
            hz[i] = ss->carriers[i].centre_hz;
            level[i] = ss->carriers[i].peak_dbfs;
            prom[i] = ss->carriers[i].prominence_db;
        }
        site_history_init(&history, app->config.site);
        installation_history_load(&app->installation, &history);
        site_history_merge(&history, hz, level, prom, ss->carrier_count,
                           ss->plan.bin_hz, survey_hour_of_day());
        installation_history_save(&app->installation, &history);
    }
    /* Whatever "Ask again" has already settled about this sweep. Cleared when
       a sweep starts, so a save can never carry the previous sweep's
       verdicts under this one's frequencies. */
    if (survey_store_write(&record, path, sizeof(path)) < 0) {
        snprintf(ss->status, sizeof(ss->status),
                 "Could not write the survey; see the terminal.");
        return;
    }
    {
        /* The name, not the path: the status line is one line and the
           directory is always the same one. */
        const char *slash = strrchr(path, '/');
        snprintf(ss->status, sizeof(ss->status),
                 "Saved %d candidates to surveys/%.64s -- compare sweeps "
                 "with scripts/survey_tool.py diff", record.candidate_count,
                 slash ? slash + 1 : path);
    }
    survey_history_refresh(app);
}
