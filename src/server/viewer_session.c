#define _POSIX_C_SOURCE 200809L

#include "server/viewer_session.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>

#include "server/browser.h"
#include "server/loop_watch.h"
#include "model/fm_view_model.h"
#include "model/adsb_view_model.h"
#include "model/gsm_view_model.h"
#include "model/lte_view_model.h"
#include "model/calibration_view_model.h"
#include "model/settings_view_model.h"
#include "model/srd_view_model.h"
#include "model/tetra_view_model.h"
#include "runtime/frame_advance.h"
#include "server/process_cpu.h"
#include "model/receiver_view_model.h"
#include "runtime/debug_log.h"
#include "model/scope_view_model.h"
#include "model/survey_view_model.h"
#include "runtime/runtime.h"
#include "server/viewer_link.h"

/* How often the link is serviced between blocks. Short enough that a
   65.5 ms block is never delayed by more than a fraction of its own
   period, long enough that an idle session (no client, no new block)
   costs nothing -- select() inside viewer_link_poll() sleeps the
   difference rather than this loop spinning. */
#define VIEWER_SESSION_POLL_MS 20

/* How often the server-CPU half of link_health is re-sampled -- a block
   is 65.5 ms and the counters it feeds barely move in that time, so
   recomputing a percentage every block would be noise wearing the shape
   of a measurement (ticket 08). The sent/dropped counts and high-water
   mark are still published every iteration, same as receiver_state. */

/*
 * The loop's own clock origin (`viewer_session_run()`'s `started`), so
 * `viewer_session_handle_command()` -- called from inside
 * `viewer_link_poll()`, not from the loop body -- can hand `survey_start()`
 * a `now` on the *same* clock `update_survey()` ticks every iteration
 * (`monotonic_seconds() - started`), rather than the raw, unrelated origin
 * `monotonic_seconds()` alone reads from.
 *
 * `monotonic_seconds()` is always a real clock; the fault is two callers of
 * one function disagreeing about what `now` means. Found live, not read: a
 * scripted `view survey` retuned once and the sweep never advanced past its
 * first step, because `s->step_started_at` was set from this handler's raw
 * `monotonic_seconds()` (tens of thousands of seconds of host uptime) while
 * every later tick measured elapsed time against the loop's small,
 * relative-to-`started` `now` -- `now - step_started_at` was deeply negative
 * and stayed that way, which `survey_step_phase_at()` reads as "still
 * settling" forever.
 */
static double viewer_session_started_at;

/* One of a view's own controls. Each says why it refused in `error`. */
static int handle_action(struct app *app, const struct viewer_command *cmd,
                         char *error, size_t cap) {
    switch (cmd->action) {
    case VIEWER_ACTION_FM_TUNE:
        return decode_fm_tune(app, cmd->hz, error, cap);
    case VIEWER_ACTION_SRD_TUNE:
        return decode_srd_tune(app, cmd->hz, error, cap);
    case VIEWER_ACTION_SRD_DOWN:
        return decode_srd_step(app, -1, error, cap);
    case VIEWER_ACTION_SRD_UP:
        return decode_srd_step(app, +1, error, cap);
    case VIEWER_ACTION_SRD_HOME:
        return decode_srd_home(app, error, cap);
    case VIEWER_ACTION_ADSB_HOME:
        return decode_adsb_home(app, error, cap);
    case VIEWER_ACTION_GSM_BACK:
        return decode_gsm_back(app, error, cap);
    case VIEWER_ACTION_LTE_BAND:
        return decode_lte_band(app, cmd->value, error, cap);
    case VIEWER_ACTION_LTE_READ_AGAIN:
        return decode_lte_read_again(app, error, cap);
    case VIEWER_ACTION_LTE_CELL:
        return decode_lte_cell(app, cmd->value, error, cap);
    case VIEWER_ACTION_LTE_ANY:
        return decode_lte_cell(app, -1, error, cap);
    case VIEWER_ACTION_NR_BAND:
        return decode_nr_band(app, cmd->value, error, cap);
    case VIEWER_ACTION_NR_CELL:
        return decode_nr_cell(app, cmd->value, error, cap);
    case VIEWER_ACTION_NR_AT:
        return decode_nr_at(app, cmd->hz,
                            monotonic_seconds() - viewer_session_started_at,
                            error, cap);
    case VIEWER_ACTION_GSM_RECORD:
        return decode_record(app, DECODE_GSM, 0.0, error, cap);
    case VIEWER_ACTION_LTE_RECORD:
        return decode_record(app, DECODE_LTE, 0.0, error, cap);
    case VIEWER_ACTION_ADSB_RECORD:
        return decode_record(app, DECODE_ADSB, 0.0, error, cap);
    case VIEWER_ACTION_SRD_RECORD:
        return decode_record(app, DECODE_SRD, cmd->seconds, error, cap);
    case VIEWER_ACTION_SRD_AUTOSAVE:
        app->srd.auto_save_staging = cmd->value;
        return 0;
    case VIEWER_ACTION_SIGNAL_OPEN:
        return decode_signal_open(app, cmd->hz,
                                  monotonic_seconds() -
                                      (double)cmd->row_ms / 1000.0,
                                  error, cap);
    case VIEWER_ACTION_SIGNAL_SAVE:
        return signal_pick_save(&app->signal, monotonic_seconds(), error,
                                cap);
    case VIEWER_ACTION_SIGNAL_REPORT:
        return signal_pick_report(&app->signal, error, cap);
    case VIEWER_ACTION_SIGNAL_CLOSE:
        signal_pick_close(&app->signal);
        return 0;
    case VIEWER_ACTION_GSM_FILTER:
        gsm_session_set_option(&app->gsm.session, GSM_OPT_FILTER, cmd->value);
        return 0;
    case VIEWER_ACTION_GSM_FNCFO:
        gsm_session_set_option(&app->gsm.session, GSM_OPT_FINECFO,
                               cmd->value);
        return 0;
    case VIEWER_ACTION_GSM_TRELLIS:
        gsm_session_set_option(&app->gsm.session, GSM_OPT_TRELLIS,
                               cmd->value);
        return 0;
    case VIEWER_ACTION_ADSB_HOLD:
        app->adsb.hold_last_good = cmd->value;
        return 0;
    }
    snprintf(error, cap, "unimplemented control");
    return -1;
}

/*
 * Ticket 06's inbound half, wired to the same path every other retune
 * caller uses -- `retune_receiver()` and the transaction in
 * receiver_runtime.c, stop/apply/flush/read-back/restart with rollback
 * at each step. This does not get its own path, and on failure it quotes
 * `app->receiver_error`, the one buffer that already owns the reason a
 * retune failed, rather than inventing a second message for the wire.
 */
static int viewer_session_handle_command(void *ctx, const struct viewer_command *cmd,
                                         char *error, size_t error_cap) {
    struct app *app = ctx;

    /* A confirmation pass has the receiver, and everything else waits on it.
       Anything that starts the survey on something else would strand what the
       pass borrowed, and the next retune would be undone later. */
    if (survey_session_confirming(&app->survey.session) &&
        (cmd->type == VIEWER_COMMAND_SWEEP ||
         (cmd->type == VIEWER_COMMAND_SELECT &&
          cmd->select == VIEWER_SELECT_CANDIDATE) ||
         (cmd->type == VIEWER_COMMAND_SURVEY &&
          cmd->survey_action == VIEWER_SURVEY_WATCH))) {
        snprintf(error, error_cap, "%s",
                 "still asking again; wait for it to finish");
        return -1;
    }
    if (viewer_command_moves_receiver(cmd) && drift_check_end(app) < 0) {
        snprintf(error, error_cap, "%s", app->receiver_error);
        return -1;
    }
    switch (cmd->type) {
    case VIEWER_COMMAND_TUNE:
        if (retune_receiver(app, cmd->hz, app->applied.ppm) < 0) {
            snprintf(error, error_cap, "%s", app->receiver_error);
            return -1;
        }
        return 0;
    case VIEWER_COMMAND_ACTION:
        return handle_action(app, cmd, error, error_cap);
    case VIEWER_COMMAND_FFT: {
        /*
         * This run only, the Scope header's stepper: set the size in use and
         * let the Settings panel's working copy follow, but persist nothing --
         * persisting is `set fft` + `apply`. It is honoured while the Scope
         * owns the spectrum (screen_scope_owns_spectrum), so it needs no
         * retune and restarts nothing.
         */
        int choice = sdr_dsp_fft_choice_of(cmd->value);

        if (choice < 0) {
            snprintf(error, error_cap,
                     "not a transform size this program offers");
            return -1;
        }
        app->sv.fft_size = sdr_dsp_fft_choice(choice);
        app->set.fft_choice = choice;
        return 0;
    }
    case VIEWER_COMMAND_VIEW:
        /*
         * `set_tab()` and `set_decode()` are the one way a screen is changed.
         * `monotonic_seconds()` rather than a `now` threaded in from the
         * caller: this handler runs from inside `viewer_link_poll()`, at a
         * moment between blocks that frame_advance()'s own `now` does not
         * reach.
         *
         * The decode kind is set *before* the tab: switching to the Decode tab
         * first enters whichever kind is already recorded and then leaves it
         * again on the way to the one asked for, retuning twice.
         * `set_decode()` off the Decode tab only records the choice, which is
         * exactly what is wanted here.
         */
        {
            double now = monotonic_seconds() - viewer_session_started_at;

            /*
             * Leaving for a tab puts the overlays away. Left up, a visit to
             * Calibration stopped every decode view and the drift re-check for
             * the rest of the session. Before the switch, so a borrowed
             * receiver is given back before the next view takes it.
             */
            if (cmd->screen != VIEWER_SCREEN_SETTINGS &&
                cmd->screen != VIEWER_SCREEN_CALIBRATION &&
                close_overlays(app) < 0) {
                snprintf(error, error_cap, "%s",
                         app->receiver_error[0]
                             ? app->receiver_error
                             : "the calibration would not give the receiver "
                               "back");
                return -1;
            }
            switch (cmd->screen) {
            case VIEWER_SCREEN_SURVEY:
                set_tab(app, TAB_SURVEY, now);
                break;
            case VIEWER_SCREEN_FM:
                set_decode(app, DECODE_FM, now);
                set_tab(app, TAB_DECODE, now);
                break;
            case VIEWER_SCREEN_GSM:
                set_decode(app, DECODE_GSM, now);
                set_tab(app, TAB_DECODE, now);
                break;
            case VIEWER_SCREEN_ADSB:
                set_decode(app, DECODE_ADSB, now);
                set_tab(app, TAB_DECODE, now);
                break;
            case VIEWER_SCREEN_TETRA:
                set_decode(app, DECODE_TETRA, now);
                set_tab(app, TAB_DECODE, now);
                break;
            case VIEWER_SCREEN_SRD:
                set_decode(app, DECODE_SRD, now);
                set_tab(app, TAB_DECODE, now);
                break;
            case VIEWER_SCREEN_LTE:
                set_decode(app, DECODE_LTE, now);
                set_tab(app, TAB_DECODE, now);
                break;
            case VIEWER_SCREEN_NR:
                set_decode(app, DECODE_NR, now);
                set_tab(app, TAB_DECODE, now);
                break;
            /*
             * The overlays are opened rather than tabbed to, because that is
             * what they are: full-screen modals orthogonal to the tab bar
             * (ADR-0008). `receiver_state.screen` then reports the overlay
             * rather than the tab underneath, so a browser follows.
             */
            case VIEWER_SCREEN_SETTINGS:
                open_settings(app);
                break;
            case VIEWER_SCREEN_CALIBRATION:
                /* Settings opens over calibration, so coming back is closing
                   it: opening again would throw away the run underneath. */
                app->set.open = 0;
                if (!app->cal.open)
                    open_calibration(app);
                break;
            case VIEWER_SCREEN_SCOPE:
            default:
                set_tab(app, TAB_SCOPE, now);
                break;
            }
        }
        {
            char screen[16];

            receiver_screen_name(screen, sizeof(screen), app->tab, app->decode,
                                 app->set.open, app->cal.open);
            debug_log_write("view", "%s", screen);
        }
        return 0;
    case VIEWER_COMMAND_SET:
        /*
         * Staging only -- the same thing `handle_settings_input()` does, and
         * the reason `set` and `apply` are two commands: one step of a
         * stepper must not restart acquisition, and `settings_apply()`
         * validates the staged set *together*, so a rejected PPM must not
         * also lose a transform size the reader had just chosen.
         */
        switch (cmd->setting) {
        case VIEWER_SETTING_PPM:
            settings_stage_ppm(app, cmd->ppm);
            break;
        case VIEWER_SETTING_FFT: {
            int choice = sdr_dsp_fft_choice_of(cmd->value);

            if (choice < 0) {
                snprintf(error, error_cap,
                         "not a transform size this program offers");
                return -1;
            }
            app->set.fft_choice = choice;
            break;
        }
        case VIEWER_SETTING_GAIN:
            /* The device's list is the bound, and only the device knows it
               -- the command table left the upper end wide for exactly
               this. 0 is automatic, so the count is the last index. */
            if (cmd->value > device_gain_option_count(&app->device)) {
                snprintf(error, error_cap,
                         "this receiver has no such gain step");
                return -1;
            }
            app->set.gain_choice = cmd->value;
            break;
        case VIEWER_SETTING_DC:
            app->set.remove_dc = cmd->value;
            break;
        case VIEWER_SETTING_DRIFT:
            app->set.auto_drift = cmd->value;
            break;
        }
        app->set.error[0] = '\0';
        return 0;
    case VIEWER_COMMAND_CALIBRATE:
        /*
         * Starting, stopping or staging a measurement -- none of them applies
         * the result. A calibration writes a standing fact about this
         * receiver at this site (ADR-0018, ADR-0022), and applying it is
         * `calibrate stage` plus `apply`: one more deliberate act, which is
         * what stops a browser silently recalibrating a receiver.
         */
        if (cmd->reference == VIEWER_CALIBRATE_STAGE) {
            if (settings_stage_lock(app) < 0) {
                snprintf(error, error_cap,
                         "no stable lock to stage a correction from");
                return -1;
            }
            return 0;
        }
        if (cmd->reference == VIEWER_CALIBRATE_CLAIM) {
            if (claim_correction(app) < 0) {
                snprintf(error, error_cap, "%s", app->cal.status);
                return -1;
            }
            return 0;
        }
        if (cmd->reference == VIEWER_CALIBRATE_STOP) {
            if (calibration_stop_measuring(app) < 0) {
                snprintf(error, error_cap, "%s",
                         app->cal.status[0] ? app->cal.status
                                            : "could not stop the "
                                              "measurement");
                return -1;
            }
            return 0;
        }
        if ((cmd->reference == VIEWER_CALIBRATE_AUTO
                 ? calibration_search(app)
             : cmd->reference == VIEWER_CALIBRATE_SCAN_GSM
                 ? calibration_scan_gsm(app)
             : cmd->reference == VIEWER_CALIBRATE_SCAN_LTE
                 ? calibration_scan_lte(app, cmd->value)
                 : calibration_measure_on(
                       app,
                       cmd->reference == VIEWER_CALIBRATE_LTE
                           ? CALIBRATE_ON_LTE
                       : cmd->reference == VIEWER_CALIBRATE_GPS
                           ? CALIBRATE_ON_GPS : CALIBRATE_ON_GSM,
                       cmd->value)) < 0) {
            /* The overlay's own status line, quoted rather than reworded. */
            snprintf(error, error_cap, "%s",
                     app->cal.status[0] ? app->cal.status
                                        : "the calibration would not start");
            return -1;
        }
        return 0;
    case VIEWER_COMMAND_SCAN: {
        /*
         * A band walk, the "Scan band" button -- FM's band II or the LTE band
         * the picker has selected. The scan lists (and FM's waterfall marks)
         * are empty until one has run. It applies nothing -- a scan only fills
         * a list -- so unlike `calibrate` it needs no second deliberate act.
         *
         * `now` is the serve loop's relative clock, for the reason the VIEW
         * case gives: the scans stamp each step from it, and a 0.0 origin
         * would race the whole plan in one pass.
         */
        double now = monotonic_seconds() - viewer_session_started_at;

        if (cmd->scan == VIEWER_SCAN_STOP) {
            /* The Stop button names no technology, so stop whichever walk is
               running; stopping an idle one is a no-op. */
            decode_scan_stop(app);
            return 0;
        }
        if (cmd->scan == VIEWER_SCAN_GSM)
            return decode_gsm_scan(app, error, error_cap);
        if (cmd->scan == VIEWER_SCAN_NR)
            return decode_nr_scan(app, error, error_cap);
        if (cmd->scan == VIEWER_SCAN_LTE) {
            /* Without a receiver or a band there is no scan to say why. */
            if (scan_start(app, LTE_SCAN_FOR_OPERATORS, now) < 0) {
                snprintf(error, error_cap, "%s", app->lte.scan.problem[0]
                         ? app->lte.scan.problem
                         : "an LTE band scan needs a live receiver and a band");
                return -1;
            }
            return 0;
        }
        fm_scan_begin(app, now);
        if (!app->fm.scan.running) {
            /* fm_scan_begin() is void and reports its refusal in the scan's
               own status line -- "A band scan needs a live receiver.", or the
               rate being too low -- so that sentence is what a reader is told.
               */
            snprintf(error, error_cap, "%s",
                     app->fm.scan.status[0] ? app->fm.scan.status
                                            : "the band scan would not start");
            return -1;
        }
        return 0;
    }
    case VIEWER_COMMAND_SELECT: {
        /*
         * A click on a view's own list or chart, the way `tune` is a click on
         * FM's Band II table: GSM inspects a channel, LTE parks on a scan row,
         * the survey inspects a candidate. Each runtime function bounds its
         * own index -- an out-of-range value from a command changes nothing
         * rather than being refused here.
         */
        double now = monotonic_seconds() - viewer_session_started_at;

        switch (cmd->select) {
        case VIEWER_SELECT_ARFCN:
            return decode_gsm_select(app, cmd->value, error, error_cap);
        case VIEWER_SELECT_CELL:
            return decode_lte_select(app, cmd->value, error, error_cap);
        case VIEWER_SELECT_CANDIDATE:
            survey_select(app, cmd->value, now);
            break;
        }
        return 0;
    }
    case VIEWER_COMMAND_SWEEP: {
        /*
         * The Sweep button. The command carries the range and dwell as text;
         * this drops them into the survey view's own fields and calls
         * `survey_start()`, exactly what the button does -- one path, which
         * parses the spellings and borrows the receiver. A refusal (no
         * receiver, a bad range) lands in the survey's status line.
         *
         * `now` is the serve loop's relative clock, for the reason the SCAN and
         * VIEW cases give: the sweep stamps each step from it.
         */
        double now = monotonic_seconds() - viewer_session_started_at;
        struct survey_session_event event;

        if (cmd->sweep_stop) {
            survey_session_stop(&app->survey.session, &event);
            survey_obey(app, &event, now);
            return 0;
        }
        snprintf(app->survey.from, sizeof(app->survey.from), "%s",
                 cmd->sweep_from);
        snprintf(app->survey.to, sizeof(app->survey.to), "%s", cmd->sweep_to);
        snprintf(app->survey.dwell, sizeof(app->survey.dwell), "%s",
                 cmd->sweep_dwell);
        if (survey_start(app, now) < 0) {
            snprintf(error, error_cap, "%s", app->survey.session.status);
            return -1;
        }
        return 0;
    }
    case VIEWER_COMMAND_SURVEY: {
        /*
         * The survey's "Ask again" and "Watch" buttons, refusing with the
         * session's own words. `now` is the serve loop's relative clock, as
         * the SWEEP/SCAN/VIEW cases use.
         */
        double now = monotonic_seconds() - viewer_session_started_at;
        struct survey_session *ss = &app->survey.session;
        struct survey_session_event event;

        switch (cmd->survey_action) {
        case VIEWER_SURVEY_ASK:
            if (survey_session_confirming(ss) || survey_session_sweeping(ss))
                return 0;
            if (survey_session_nothing_to_ask(ss))
                snprintf(ss->status, sizeof(ss->status), "%s",
                         survey_session_nothing_to_ask(ss));
            else if (!app->receiver_mode)
                snprintf(ss->status, sizeof(ss->status),
                         "Asking again needs a live receiver.");
            else if (survey_session_confirm_changes(ss, now, &event) > 0)
                survey_obey(app, &event, now);
            return 0;
        case VIEWER_SURVEY_ASK_STOP:
            if (survey_session_confirming(ss)) {
                survey_session_confirm_abandon(ss, &event);
                survey_obey(app, &event, now);
            }
            return 0;
        case VIEWER_SURVEY_WATCH:
            if (survey_session_watch(ss, app->config.site[0] != '\0', 0, now,
                                     &event) < 0) {
                snprintf(error, error_cap, "%s", ss->status);
                return -1;
            }
            survey_obey(app, &event, now);
            return 0;
        case VIEWER_SURVEY_WATCH_STOP:
            survey_session_watch_stop(ss);
            return 0;
        case VIEWER_SURVEY_SAVE:
            /* The Save button: commit the fields first (a site typed but not
               yet committed would otherwise be lost), then write. The refusal
               (no site, nothing swept) lands in the status line. */
            if (survey_commit_installation(app, now) < 0) {
                snprintf(error, error_cap, "%s", ss->status);
                return -1;
            }
            survey_save_sweep(app);
            return 0;
        case VIEWER_SURVEY_SITE:
            snprintf(app->survey.site, sizeof(app->survey.site), "%s",
                     cmd->survey_text);
            if (survey_commit_installation(app, now) < 0) {
                snprintf(error, error_cap, "%s", ss->status);
                return -1;
            }
            return 0;
        case VIEWER_SURVEY_ANTENNA:
            snprintf(app->survey.antenna, sizeof(app->survey.antenna), "%s",
                     cmd->survey_text);
            if (survey_commit_installation(app, now) < 0) {
                snprintf(error, error_cap, "%s", ss->status);
                return -1;
            }
            return 0;
        case VIEWER_SURVEY_AROUND:
        case VIEWER_SURVEY_ZOOM:
        case VIEWER_SURVEY_BACK:
        case VIEWER_SURVEY_WATERFALL:
        case VIEWER_SURVEY_INSPECT: {
            int done = -1;

            /* These act on the survey's own claim to the receiver, so it has
               to be the screen that is up. */
            if (app->tab != TAB_SURVEY || app->cal.open || app->set.open) {
                snprintf(error, error_cap, "%s",
                         "the Survey is not the screen that is up");
                return -1;
            }
            switch (cmd->survey_action) {
            case VIEWER_SURVEY_AROUND:
                if (cmd->sweep_dwell[0]) {
                    snprintf(app->survey.dwell, sizeof(app->survey.dwell),
                             "%s", cmd->sweep_dwell);
                }
                done = survey_sweep_around(app, now);
                break;
            case VIEWER_SURVEY_ZOOM:
                done = survey_sweep_zoom(app, cmd->sweep_from, cmd->sweep_to,
                                         cmd->sweep_dwell, now);
                break;
            case VIEWER_SURVEY_BACK:
                done = survey_sweep_back(app);
                break;
            case VIEWER_SURVEY_WATERFALL:
                done = survey_open_waterfall(app, now);
                break;
            default:
                done = survey_inspect(app, now);
                break;
            }
            if (done < 0) {
                snprintf(error, error_cap, "%s", ss->status);
                return -1;
            }
            return 0;
        }
        }
        return 0;
    }
    case VIEWER_COMMAND_CANCEL:
        settings_cancel(app);
        return 0;
    case VIEWER_COMMAND_APPLY: {
        if (settings_apply(app) < 0) {
            snprintf(error, error_cap, "%s",
                     app->set.error[0] ? app->set.error
                                       : "the settings were refused");
            return -1;
        }
        return 0;
    }
    default:
        snprintf(error, error_cap, "unimplemented command");
        return -1;
    }
}

/* getenv() with the const browser_wanted() wants: it returns `char *`, and a
   lookup handing out a mutable pointer into the environment invites a
   caller to write through it. app_main.c keeps its own copy of this for the
   same reason -- both are one line, and a shared header for one line each
   is not worth the seam. */
static const char *environment(const char *name) {
    return getenv(name);
}

/* The page's last message: the program ends with the samples, and a page told
   nothing can only say that it lost the connection. Tried for a fifth of a
   second, because a socket may be holding an older message. */
static void say_it_failed(struct viewer_link *link,
                          struct receiver_view_model *rvm, const char *why) {
    struct viewer_models models;
    int i;

    memset(&models, 0, sizeof(models));
    models.receiver = rvm;
    snprintf(rvm->failure, sizeof(rvm->failure), "%s", why);
    for (i = 0; i < 10; i++) {
        models.now_ms = (uint64_t)(monotonic_seconds() * 1000.0);
        viewer_link_publish(link, VIEWER_STREAM_RECEIVER_STATE, &models);
        viewer_link_poll(link, 20);
    }
}

static enum viewer_screen screen_of_view(enum start_view view) {
    switch (view) {
    case START_VIEW_SURVEY:      return VIEWER_SCREEN_SURVEY;
    case START_VIEW_FM:          return VIEWER_SCREEN_FM;
    case START_VIEW_GSM:         return VIEWER_SCREEN_GSM;
    case START_VIEW_ADSB:        return VIEWER_SCREEN_ADSB;
    case START_VIEW_TETRA:       return VIEWER_SCREEN_TETRA;
    case START_VIEW_SRD:         return VIEWER_SCREEN_SRD;
    case START_VIEW_LTE:         return VIEWER_SCREEN_LTE;
    case START_VIEW_NR:          return VIEWER_SCREEN_NR;
    case START_VIEW_SETTINGS:    return VIEWER_SCREEN_SETTINGS;
    case START_VIEW_CALIBRATION: return VIEWER_SCREEN_CALIBRATION;
    case START_VIEW_SCOPE:
    case START_VIEW_DEFAULT:     break;
    }
    return VIEWER_SCREEN_SCOPE;
}

/* One pass of the loop, into the debug log when there is anything to say. */
static void watch_the_loop(struct loop_watch *watch, const struct app *app,
                           const struct loop_pass *pass, double now) {
    char screen[16], line[200];

    receiver_screen_name(screen, sizeof(screen), app->tab, app->decode,
                         app->set.open, app->cal.open);
    if (strcmp(screen, watch->screen) != 0) {
        if (loop_watch_summary(watch, line, sizeof(line)))
            debug_log_write("loop", "%s", line);
        loop_watch_begin(watch, screen);
    }
    if (loop_watch_pass(watch, pass, now, line, sizeof(line)))
        debug_log_write("loop", "%s", line);
}

int viewer_session_run(struct app *app) {
    /* struct viewer_link is ~12 MB (VIEWER_LINK_MAX_CLIENTS clients, each
       carrying a slot per stream sized to the largest message this link
       ever sends) -- as large a lesson as the one that already sits in
       tests/frame_advance_test.c and tests/scope_view_model_test.c: never
       a stack local. */
    static struct viewer_link link;
    double started = monotonic_seconds();

    viewer_session_started_at = started;
    int port = app->options.serve_port > 0 ? app->options.serve_port
                                           : VIEWER_SESSION_DEFAULT_PORT;
    int retuned = 0;
    struct loop_watch watch;
    struct process_cpu_sample cpu_previous;
    struct viewer_schedule schedule;
    /* What the messages are made of. A chart is paced on time and goes out on
       passes with no block, so these outlive the pass that filled them, and
       zeroed they have nothing to say. Static for their size; there is one
       session. */
    static struct scope_charts scope_charts;
    static struct survey_view_model survey_svm;
    static struct survey_detail_view survey_detail;
    static struct fm_view_model fm_svm;
    static struct gsm_view_model gsm_svm;
    static struct adsb_view_model adsb_svm;
    static struct tetra_view_model tetra_svm;
    static struct srd_view_model srd_svm;
    static struct lte_view_model lte_svm;
    static struct nr_view_model nr_svm;
    static struct settings_view_model settings_svm;
    static struct calibration_view_model cal_svm;
    struct viewer_models models;

    memset(&models, 0, sizeof(models));
    models.charts = &scope_charts;
    models.survey = &survey_svm;
    models.survey_detail = &survey_detail;
    models.fm = &fm_svm;
    models.gsm = &gsm_svm;
    models.adsb = &adsb_svm;
    models.tetra = &tetra_svm;
    models.srd = &srd_svm;
    models.lte = &lte_svm;
    models.nr = &nr_svm;
    models.settings = &settings_svm;
    models.calibration = &cal_svm;
    viewer_schedule_init(&schedule);
    process_cpu_sample_now(&cpu_previous);
    loop_watch_begin(&watch, "");

    sdr_dsp_init(&app->frame.dsp);
    app->tab = TAB_SCOPE;
    if (app->config.fft_size > 0)
        app->sv.fft_size = app->config.fft_size;
    if (app->options.fft_size)
        app->sv.fft_size = app->options.fft_size;
    /*
     * ADR-0027's amendment: the bind address is loopback unless
     * `--serve-bind` said otherwise, and parse_options() has already
     * refused that combination without a token, so nothing here needs to
     * re-check it. `bind_display` is only for the messages below --
     * `INADDR_ANY` (0.0.0.0) is not itself an address a browser can be
     * pointed at, so that case gets its own sentence rather than a URL
     * built from it.
     */
    {
        uint32_t bind_addr_host;
        const char *bind_display;

        switch (app->options.serve_bind_kind) {
        case SERVE_BIND_ANY:
            bind_addr_host = INADDR_ANY;
            bind_display = NULL;
            break;
        case SERVE_BIND_ADDRESS:
            bind_addr_host = app->options.serve_bind_addr;
            bind_display = app->options.serve_bind_text;
            break;
        case SERVE_BIND_LOOPBACK:
        default:
            bind_addr_host = INADDR_LOOPBACK;
            bind_display = "127.0.0.1";
            break;
        }

        if (viewer_link_open(&link, (uint16_t)port, bind_addr_host,
                             app->options.serve_token) < 0) {
            fprintf(stderr, "Cannot open the Viewer link on %s:%d.\n",
                    bind_display ? bind_display : "0.0.0.0 (every interface)",
                    port);
            return -1;
        }
        viewer_link_set_command_handler(&link, viewer_session_handle_command,
                                        app);
        /* `--no-token`: the loud warning parse_options() already refused
           silence about -- printed before the ordinary listening line,
           not folded into it, so it reads as what it is rather than one
           clause among several. */
        if (app->options.serve_bind_kind != SERVE_BIND_LOOPBACK &&
            !app->options.serve_token)
            fprintf(stderr,
                   "WARNING: --no-token -- this Viewer link is reachable "
                   "with NO authentication at all. Anything that can reach "
                   "this port can view and control the receiver.\n");
        if (bind_display) {
            if (app->options.serve_token)
                fprintf(stderr,
                       "Viewer link listening on %s:%d -- open "
                       "http://%s:%d/?token=%s in a browser. Ctrl-C to "
                       "stop.\n",
                       bind_display, port, bind_display, port,
                       app->options.serve_token);
            else
                fprintf(stderr,
                       "Viewer link listening on %s:%d -- open "
                       "http://%s:%d/ in a browser. Ctrl-C to stop.\n",
                       bind_display, port, bind_display, port);
        } else if (app->options.serve_token) {
            /* SERVE_BIND_ANY: every interface, so there is no one address
               to print -- the operator knows which of this machine's own
               addresses the other laptop can reach. */
            fprintf(stderr,
                   "Viewer link listening on port %d, every interface -- "
                   "open http://<this machine's LAN address>:%d/?token=%s "
                   "from another machine, or http://127.0.0.1:%d/?token=%s "
                   "from here. Ctrl-C to stop.\n",
                   port, port, app->options.serve_token, port,
                   app->options.serve_token);
        } else {
            /* SERVE_BIND_ANY with --no-token: no token to fold into
               either URL. */
            fprintf(stderr,
                   "Viewer link listening on port %d, every interface -- "
                   "open http://<this machine's LAN address>:%d/ from "
                   "another machine, or http://127.0.0.1:%d/ from here. "
                   "Ctrl-C to stop.\n",
                   port, port, port);
        }
    }

    /*
     * The one moment this can happen, and the one time: after the bind
     * above, so a browser's first load never races the listener and reads
     * as the program being broken, and once, so nothing later in the loop
     * -- a reconnect, a retune -- can fire it again.
     *
     * `browser_wanted()` is where `web` and `--no-browser` and the two
     * display variables are actually decided, all of it checkable with no
     * process and no display; this is only the report of what it decided,
     * on the same stream the listening line above is on.
     */
    {
        /* Long enough for "http://127.0.0.1:" + a port + "/?token=" + the
           128-byte cap options.c enforces on a token, with room to
           spare -- sized from that cap rather than guessed, since a
           truncated token here would silently open a browser to a URL
           the token check then refuses. */
        char url[192];

        if (app->options.serve_token)
            snprintf(url, sizeof(url), "http://127.0.0.1:%d/?token=%s", port,
                    app->options.serve_token);
        else
            snprintf(url, sizeof(url), "http://127.0.0.1:%d/", port);
        if (browser_wanted(&app->options, environment)) {
            if (browser_open(url) == 0)
                fprintf(stderr, "Opening it in a browser.\n");
            else
                fprintf(stderr, "Could not start a browser; open the URL "
                                "above yourself.\n");
        } else if (app->options.command == COMMAND_WEB) {
            fprintf(stderr, app->options.no_browser
                                ? "Not opening a browser: --no-browser.\n"
                                : "Not opening a browser: no DISPLAY or "
                                  "WAYLAND_DISPLAY.\n");
        }
    }

    /* The tab asked for, by the command a click on it sends. The page follows
       the screen it is told is up. */
    if (app->options.view != START_VIEW_DEFAULT) {
        struct viewer_command open;
        char error[160] = "";

        memset(&open, 0, sizeof(open));
        open.type = VIEWER_COMMAND_VIEW;
        open.screen = screen_of_view(app->options.view);
        if (viewer_session_handle_command(app, &open, error,
                                          sizeof(error)) < 0)
            fprintf(stderr, "Cannot open that view: %s\n", error);
    }

    while (!stop_requested()) {
        struct slot_snapshot snapshot;
        double now = monotonic_seconds() - started;
        int spectrum_updated;
        struct scope_view_model svm;
        uint32_t tuning_generation;
        int stream;
        uint32_t generation = app->applied.generation;
        double advanced, published;

        /*
         * A scripted, one-shot retune for exercising the tuning generation
         * without a Viewer -- see options.h's comment on
         * serve_retune_after_seconds. Independent of ticket 06's `tune`
         * command, which goes through the same retune_receiver() call
         * right below rather than a path of its own.
         */
        if (!retuned && app->options.serve_retune_after_seconds > 0.0 &&
            now >= app->options.serve_retune_after_seconds) {
            retune_receiver(app, app->options.serve_retune_to_hz,
                           app->applied.ppm);
            retuned = 1;
        }

        spectrum_updated = frame_advance(app, &snapshot, now,
                                         scope_requested_fft_size(app));
        advanced = monotonic_seconds() - started;
        {
            struct scope_view_model_input in;
            struct acquisition_recording recording;
            struct signal_view_model signal;

            in.frame = &app->frame;
            in.sv = &app->sv;
            in.applied = &app->applied;
            in.device = &app->device;
            in.tab = (int)app->tab;
            in.decode = (int)app->decode;
            in.settings_open = app->set.open;
            in.calibration_open = app->cal.open;
            in.live = app->receiver_mode;
            in.waterfall_floor_dbfs = app->waterfall_lower_dbfs;
            acquisition_recording_report(&app->acq, &recording);
            in.recording = &recording;
            signal_view_model_build(&app->signal, monotonic_seconds(),
                                    &signal);
            in.signal = &signal;
            scope_view_model_build(&in, &svm);
            if (receiver_clock_poll(&app->clock, &app->source, now))
                update_pulse_drift(app, monotonic_seconds());
            receiver_correction_build(&app->cal, monotonic_seconds(),
                                      &svm.receiver);
            receiver_clock_build(&app->clock, &svm.receiver);
            snprintf(svm.receiver.source, sizeof(svm.receiver.source), "%s",
                     app->source_label);
        }
        tuning_generation = svm.receiver.tuning_generation;
        models.scope = &svm;
        models.receiver = &svm.receiver;
        models.tuning_generation = tuning_generation;
        models.now_ms = (uint64_t)(monotonic_seconds() * 1000.0);
        models.now_seconds = now;

        /* What a block is made into, whatever tab is open. Without a block
           there is nothing new to build. */
        if (spectrum_updated) {
            if (viewer_link_wanted(&link, VIEWER_STREAM_MAGNITUDE))
                scope_charts_magnitude(&svm, &scope_charts);
            if (viewer_link_wanted(&link, VIEWER_STREAM_SCATTER))
                scope_charts.scatter_points = (int)scope_scatter_points(
                    app->frame.i_samples, app->frame.q_samples,
                    app->frame.pair_count, app->device.full_scale,
                    scope_charts.scatter_i, scope_charts.scatter_q,
                    SCOPE_CHART_POINTS);
            {
                struct survey_record_tuning tuning;
                int selected = app->survey.selected;
                double selected_hz = 0.0;

                survey_tuning_from(&tuning, app);
                survey_view_model_build(&app->survey.session, &tuning,
                                        &survey_svm);
                survey_places_build(&app->config, &app->installation,
                                    &survey_svm);
                /* Which candidate is selected is the survey view's to say;
                   the session has what was measured of it. */
                if (selected >= 0 && selected < app->survey.session.peak_count)
                    selected_hz = survey_session_bin_hz(
                        &app->survey.session,
                        app->survey.session.peaks[selected].index);
                survey_detail_view_build(&app->survey.session, &tuning,
                                         selected, selected_hz,
                                         &survey_detail);
            }
            fm_view_model_build(&app->fm, &fm_svm);
            /* Taken once: on a screen that is not decoding FM, the last
               block's sound would otherwise be sent over and over. A scan
               stops on every carrier for a moment and is not listening. */
            if (app->fm.block_audio_frames > 0 && !app->fm.scan.running)
                viewer_link_publish_fm_sound(&link, app->fm.block_audio,
                                             app->fm.block_audio_frames,
                                             fm_audio_rate(&app->fm.audio),
                                             tuning_generation, models.now_ms);
            app->fm.block_audio_frames = 0;
            gsm_view_model_build(&app->gsm, &app->bandscan,
                                 &app->frame.signal_stats,
                                 app->frame.signal_stats_ready,
                                 acquisition_recording_status(&app->acq, NULL,
                                                              NULL, 0),
                                 app->receiver_mode, &gsm_svm);
            adsb_view_model_build(&app->adsb, app->applied.frequency_hz,
                                  app->applied.sample_rate_hz,
                                  app->receiver_mode,
                                  app->frame.have_samples, &adsb_svm);
            tetra_view_model_build(&app->tetra, &tetra_svm);
            srd_view_model_build(&app->srd, app->applied.frequency_hz,
                                 app->applied.sample_rate_hz,
                                 app->receiver_mode, &srd_svm);
            /* The tuning it is handed is the applied one, because the crystal
               error in ppm is that offset over *this* carrier and means
               nothing without it. */
            {
                const struct lte_band *lte_band = selected_band(app);
                struct lte_view_context lte_ctx;

                memset(&lte_ctx, 0, sizeof(lte_ctx));
                const struct lte_band *tuned =
                    lte_band_for_earfcn(app->lte.earfcn);

                lte_ctx.centre_hz = app->applied.frequency_hz;
                lte_ctx.band_number = lte_band ? lte_band->band : 0;
                lte_ctx.tuned_band = tuned ? tuned->band : 0;
                lte_ctx.tuned_band_name = tuned ? tuned->name : NULL;
                if (lte_band) {
                    lte_ctx.scan_channels = lte_scan_count(lte_band);
                    lte_ctx.scan_first_pass_seconds =
                        lte_scan_first_pass_seconds(lte_band);
                    lte_ctx.scan_all_seconds = lte_scan_seconds(lte_band);
                }
                if (lte_band && app->lte.scan.phase == LTE_SCAN_SWEEP)
                    lte_earfcn_downlink_hz(
                        lte_scan_candidate(lte_band,
                                           app->lte.scan.candidate),
                        &lte_ctx.scan_candidate_hz);
                lte_ctx.on_grid = lte_on_grid(app);
                lte_ctx.receiver_mode = app->receiver_mode;
                lte_ctx.now = now;
                lte_ctx.band_count = view_lte_bands(app, lte_ctx.bands);
                lte_ctx.nr_band_count = nr_view_bands(app, lte_ctx.nr_bands);
                lte_view_model_build(&app->lte, &lte_ctx, &lte_svm);
            }
            if (viewer_link_wanted(&link, VIEWER_STREAM_NR_STATE)) {
                struct nr_view_context nr_ctx;

                nr_ctx.band = nr_view_band(app);
                nr_ctx.band_count = nr_view_bands(app, nr_ctx.bands);
                nr_ctx.elsewhere = app->nr.elsewhere;
                nr_ctx.starved = app->nr.starved;
                nr_ctx.centre_hz = app->applied.frequency_hz;
                nr_ctx.receiver_mode = app->receiver_mode;
                nr_ctx.can_start = nr_scan_can_start(app, nr_ctx.band);
                nr_ctx.can_ask_sib1 = nr_scan_can_ask_sib1(
                    app->receiver_mode, app->device.rate_max_hz,
                    app->applied.sample_rate_hz);
                nr_view_model_build(&app->nr.scan, &app->nr.watch, &nr_ctx,
                                    &nr_svm);
            }
        }
        /* The three that are made from the clock rather than from a block. */
        if (viewer_schedule_due(&schedule, VIEWER_STREAM_SETTINGS_STATE,
                                spectrum_updated, now, tuning_generation))
            settings_view_model_build(&app->set, &app->device,
                                      app->receiver_mode,
                                      app->applied_manual_gain,
                                      app->applied_gain_tenths,
                                      app->applied.ppm, app->sv.fft_size,
                                      app->remove_dc, app->cal.auto_drift,
                                      app->applied.sample_rate_hz,
                                      &settings_svm);
        if (viewer_schedule_due(&schedule, VIEWER_STREAM_CAL_STATE,
                                spectrum_updated, now, tuning_generation)) {
            /* `cal.started_at` is on the monotonic clock, not this loop's.
               Handed `now`, the gate read as "too soon" for ever and the page
               never showed a lock. */
            calibration_view_model_build(&app->cal, monotonic_seconds(),
                                         app->applied.ppm,
                                         app->bandscan.running,
                                         &app->set.staged_lock, &cal_svm);
            calibration_claim_build(&app->installation, &cal_svm);
            calibration_gps_build(&app->clock, &cal_svm);
            calibration_passed_build(&app->startup.session, &cal_svm);
        }
        if (viewer_schedule_due(&schedule, VIEWER_STREAM_LINK_HEALTH,
                                spectrum_updated, now, tuning_generation)) {
            struct process_cpu_sample cpu_now;

            if (process_cpu_sample_now(&cpu_now) == 0) {
                models.server_cpu_percent =
                    process_cpu_percent(&cpu_previous, &cpu_now);
                cpu_previous = cpu_now;
            }
        }

        for (stream = 0; stream < VIEWER_STREAM_COUNT; stream++) {
            if (!viewer_schedule_due(&schedule, stream, spectrum_updated, now,
                                     tuning_generation))
                continue;
            viewer_link_publish(&link, stream, &models);
            viewer_schedule_sent(&schedule, stream, now, tuning_generation);
        }

        published = monotonic_seconds() - started;
        /* A block at LTE's borrowed rate is 8.5 ms, and the usual wait would
           sleep through two of every three. It is held four seconds at most. */
        viewer_link_poll(&link, lte_sib1_session_borrowing(&app->lte.sib1)
                                    ? 1 : VIEWER_SESSION_POLL_MS);
        if (debug_log_active()) {
            struct loop_pass pass;
            double end = monotonic_seconds() - started;
            double waited = VIEWER_SESSION_POLL_MS / 1000.0;

            /* The poll sleeps when nothing is happening, which is not work. */
            pass.seconds[LOOP_ADVANCE] = advanced - now;
            pass.seconds[LOOP_PUBLISH] = published - advanced;
            pass.seconds[LOOP_LINK] =
                end - published > waited ? end - published - waited : 0.0;
            pass.block_seconds = app->applied.sample_rate_hz
                                     ? (double)SAMPLE_BLOCK_PAIRS /
                                           app->applied.sample_rate_hz
                                     : 0.0;
            pass.had_block = spectrum_updated;
            pass.retuned = app->applied.generation != generation;
            watch_the_loop(&watch, app, &pass, end);
        }

        if (snapshot.worker_failed) {
            fprintf(stderr, "Acquisition failed: %s\n",
                   snapshot.worker_error);
            say_it_failed(&link, &svm.receiver, snapshot.worker_error);
            viewer_link_close(&link);
            return -1;
        }
        if (snapshot.worker_done && !app->receiver_mode) {
            fprintf(stderr, "End of capture.\n");
            break;
        }
        if (viewer_duration_elapsed(now, app->options.duration_seconds))
            break;
    }

    {
        char line[200];

        if (loop_watch_summary(&watch, line, sizeof(line)))
            debug_log_write("loop", "%s", line);
    }
    viewer_link_close(&link);
    return 0;
}
