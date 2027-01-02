#ifndef RUNTIME_H
#define RUNTIME_H

#include <stdint.h>

#include "core/hertz.h"
#include "runtime/app.h"
#include "tech/lte_scan_session.h"
#include "tech/nr_scan.h"
#include "runtime/survey_record.h"
#include "runtime/survey_session.h"
#include "core/reading_origin.h"

/*
 * What the per-block step calls, for every frontend.
 *
 * What `frame_advance()` dispatches to, and what a technology's runtime exposes
 * to it. If the shared per-block step calls it, or it advances a decode, it
 * belongs here.
 */

#include "runtime/receiver_lease.h"

struct app;

/*
 * Moving the receiver, and borrowing it.
 *
 * A scan borrows the receiver, walks it across band II and gives it back.
 * The retunes are defined in `app_runtime.c` and the borrowing in
 * `receiver_borrow.c`.
 *
 * `receiver_lease.h` is the rule the borrow functions enforce and says why.
 * All of them are no-ops that report success in file mode, because a capture
 * holds one tuning and nothing can move it -- so a caller does not have to
 * guard each one with `app->receiver_mode`.
 */
int retune_receiver(struct app *app, hertz frequency, double ppm);
/* The same, changing the sample rate with the tuning. Only LTE needs it. */
int retune_receiver_at_rate(struct app *app, hertz frequency,
                            uint32_t sample_rate, double ppm);
/* Take the receiver where it stands, without moving it. For an owner that
   tunes later, or several times, or not at all. `busy` says when moving it
   would cut something in two, and is NULL when nothing of this owner's can be:
   a walk with a claim of its own answers for itself. */
int receiver_borrow(struct app *app, struct receiver_lease_token *token,
                    receiver_busy_fn busy);
/* Take it and move it in one step: on a refusal the token is cancelled, since
   retune_receiver*() has already put the hardware back. `sample_rate` of 0
   means "leave the rate alone". */
int receiver_borrow_at(struct app *app, struct receiver_lease_token *token,
                       receiver_busy_fn busy, hertz frequency,
                       uint32_t sample_rate);
/* Move it under a claim already held, which then knows where it left it. A
   rate the receiver would not take exactly is a refusal like any other, and it
   goes back to where it was. With no claim it only moves. */
int receiver_tune_held(struct app *app,
                       const struct receiver_lease_token *token,
                       hertz frequency, uint32_t sample_rate);
/* One step of a walk: move the receiver under a claim already held, or under
   none, and say in `arrived` when it got there. Moving takes about as long as a
   settle lasts, so a settle timed from before the move is over on arrival. A
   `sample_rate` of 0 leaves the rate alone. Not done on a refusal: `arrived` is
   then left as it was, and the reason is in `app->receiver_error`. */
int receiver_walk(struct app *app, const struct receiver_lease_token *token,
                  hertz frequency, uint32_t sample_rate, double *arrived);
/* Whether it is no longer where this claim left it: where it was found, or put
   by one of the calls here. An owner that calls retune_receiver() itself has
   not told its claim. */
int receiver_moved(const struct app *app,
                   const struct receiver_lease_token *token);
/* Whether any claim is partway through something. Nobody asked for the drift
   re-check's retune, so it waits for that. */
int receiver_busy(const struct app *app);
int receiver_return(struct app *app, struct receiver_lease_token *token);
/* Give up the claim and keep the tuning: the survey's "Open waterfall". */
int receiver_commit(struct app *app, struct receiver_lease_token *token);

/* The clock every runtime path uses, and the origin of every `now` they are
   handed. */
double monotonic_seconds(void);


/*
 * The band scan and the recorder, both shared between technologies.
 */
int start_scan(struct app *app);
/* Give the receiver back if a scan is holding it. A no-op otherwise. */
void scan_release_receiver(struct app *app);
/* Start a timestamped capture in captures/, with the sidecar describing the
   tuning it was taken at. `basename` names the file, `technology` goes in the
   sidecar, and the GSM fields are 0 for a technology that has no channel.
   Shared because recording is not a property of either decode view. */
int start_capture_record(struct app *app, const char *basename,
                         const char *technology, int arfcn,
                         double carrier_offset_hz, double seconds);
/* Why it refuses during the drift check. */
#define RECORD_DRIFT_REFUSAL                                               \
    "the calibration is being checked, try again in a few seconds"

/* Which decode's waterfall is on show, as a capture's sidecar names it, or
   NULL when none is. */
const char *waterfall_technology(const struct app *app);

/* --- GSM: the channel, the synchronization decode, the view's own state --- */

/* A block to the decode. Each `event` is what it read, for the scripted report;
   NULL when nobody asks. */
void update_gsm_sch(struct app *app, double now,
                    struct gsm_session_event *event);
void enter_gsm(struct app *app, double now);
void leave_gsm(struct app *app);
void view_gsm_defaults(struct app *app);
int start_record(struct app *app);
void gsm_tune_selected(struct app *app, int arfcn);

/* --- ADS-B: the tuning, one block of Mode S, the log's row format --- */

/* How many messages the block put at the top of the log. */
int update_adsb(struct app *app, double now);
int adsb_tuned(const struct app *app);
void enter_adsb(struct app *app, double now);
void leave_adsb(struct app *app);
void view_adsb_defaults(struct app *app);

/* --- TETRA: one carrier, one block, to a network identity --- */

void update_tetra(struct app *app, double now,
                  struct tetra_session_event *event);

/* --- SRD 430-440 MHz: the tuning, one block of OOK/Manchester --- */

void update_srd(struct app *app, double now, struct srd_session_event *event);
void view_srd_defaults(struct app *app);
/* Whether the receiver is tuned within the SRD band and fast enough to see
   it, the same shape as adsb_tuned() above -- off it, the view offers a
   retune affordance instead of decoding silence. */
int srd_tuned(const struct app *app);
/* Entering the view retunes the receiver to 434 MHz when it is not already
   within the SRD band -- the same shape as enter_gsm()/enter_lte(), because
   a manual "Retune to 434 MHz" click depends on a click landing correctly,
   and the whole point of opening this view is to be listening in the right
   place. leave_srd() gives the borrowed tuning back. */
void enter_srd(struct app *app, double now);
void leave_srd(struct app *app);
/* Both return -1 when the receiver would not move. */
int srd_tune(struct app *app, hertz hz);
int srd_tune_arrow(struct app *app, int direction);

/*
 * The bands this receiver can sweep, for whichever panel is drawing the row.
 *
 * One accessor because **two panels draw the same row** -- the LTE view's
 * header and the calibration overlay's 4G arrangement -- and two copies of
 * "which bands" is how they come to disagree about what the buttons mean.
 * It used to be a compiled-in literal that both read, which had the same
 * effect and was wrong about every tuner but one.
 *
 * `out` must hold LTE_BANDS_MAX. Returns the count, which is **0 for a
 * capture**: its profile reaches one frequency, so it sweeps no band.
 */
static inline int view_lte_bands(const struct app *app, int *out) {
    if (!app || !out)
        return 0;
    return lte_bands_reachable(app->device.tune_lower_hz,
                               app->device.tune_upper_hz, out,
                               LTE_BANDS_MAX);
}

/* A bare frequency, whichever view is up: refused while something is
   walking the receiver about. */
int command_tune(struct app *app, hertz hz, char *error, size_t cap);

/*
 * The decode views' own controls, as a browser asks for them
 * (decode_controls.c). Each returns 0, or -1 with the reason in `error`; none
 * of them but the scan's stop acts unless its view is the screen that is up,
 * because they move a receiver that view has borrowed.
 */
int decode_fm_tune(struct app *app, hertz hz, char *error, size_t cap);
int decode_fm_scan(struct app *app, char *error, size_t cap);
int decode_lte_scan(struct app *app, double now, char *error, size_t cap);
/* The signal at `hz` on the row drawn `age_seconds` ago, off whichever
   waterfall is up. */
int decode_signal_open(struct app *app, double hz, double age_seconds,
                       char *error, size_t cap);
int decode_srd_tune(struct app *app, hertz hz, char *error, size_t cap);
int decode_srd_step(struct app *app, int direction, char *error, size_t cap);
/* The "Retune to 434 MHz" and "Retune to 1090 MHz" buttons. */
int decode_srd_home(struct app *app, char *error, size_t cap);
int decode_adsb_home(struct app *app, char *error, size_t cap);
int decode_nr_scan(struct app *app, char *error, size_t cap);
int decode_nr_band(struct app *app, int number, char *error, size_t cap);
int decode_nr_cell(struct app *app, int entry, char *error, size_t cap);
/* Leave the LTE view for the 5G one and look at one frequency there. */
int decode_nr_at(struct app *app, hertz hz, double now, char *error,
                 size_t cap);
int decode_wifi_scan(struct app *app, char *error, size_t cap);
int decode_wifi_channel(struct app *app, int channel, char *error,
                        size_t cap);
int decode_wifi_band(struct app *app, int band, char *error, size_t cap);
/* The frame log, to a file. The view's notice says which. */
int decode_wifi_save(struct app *app, char *error, size_t cap);
int decode_gsm_scan(struct app *app, char *error, size_t cap);
int decode_gsm_back(struct app *app, char *error, size_t cap);
int decode_gsm_select(struct app *app, int arfcn, char *error, size_t cap);
int decode_lte_band(struct app *app, int number, char *error, size_t cap);
int decode_lte_read_again(struct app *app, char *error, size_t cap);
int decode_lte_select(struct app *app, int row, char *error, size_t cap);
/* One cell of the carrier the LTE view is on, or with -1 any of them. */
int decode_lte_cell(struct app *app, int pci, char *error, size_t cap);
/* Records the way that view's own button does. `seconds` is SRD's; the others
   always take the button's two. */
int decode_record(struct app *app, enum decode_kind kind, double seconds,
                  char *error, size_t cap);

/* No channel inspected, the receiver left where it is. */
void gsm_back_to_scan(struct app *app);
/* After somebody else's scan gave the receiver back: the GSM view is still on
   the channel it was inspecting, so it is named again. Returns 0 when it was
   on none. */
int gsm_resume_inspecting(struct app *app);
/* The GSM view's own scan: shown inline, and choosing the best channel when it
   is done. Returns -1 with `receiver_error` set. */
int gsm_scan_begin(struct app *app);
/* Abandon a scan from outside it and return the receiver. */
void gsm_scan_stop(struct app *app);

/* The picker's band, by its place in view_lte_bands()'s list. What the last
   band found is dropped with it. */
void lte_choose_band(struct app *app, int index);

/* --- LTE: the 1.92 MS/s grid, the band scan, one block's cell search --- */

int update_lte(struct app *app, double now);
void view_lte_defaults(struct app *app);
/* The Scope's and the survey's starting numbers. Set by `main()` before any
   window exists, so they cannot live beside a drawing. */
void view_scope_defaults(struct app *app);
void view_survey_defaults(struct app *app);
/* The ppm correction, applied to whatever device is open. */
int set_frequency_correction(struct device_session *source, double ppm);
/* The LTE view borrows the receiver: it needs 1.92 MS/s and a carrier centre,
   and gives both back on the way out. */
void enter_lte(struct app *app, double now);
void leave_lte(struct app *app);
/* The band scan. Driven every frame, not only when a block arrives, because
   most of its time is spent waiting for the tuner. */
void update_lte_scan(struct app *app, double now, int have_block);
/* Start one, by band number rather than by button. Returns 0 when it began.
   Shared with the headless scan (ADR-0012). -1 with `app->lte.scan.problem`
   empty is a band this receiver does not reach. */
int lte_scan_begin(struct app *app, int band_number,
                   enum lte_scan_purpose purpose, double now);

/* Begin the kept samples again, at the tuning in force. */
void ring_follow_tuning(struct app *app);

/*
 * Walk a 5G band: `app->nr.scan` has the cells that read, or came back when
 * asked again, or could not be, and the operators of those whose SIB1 read. A
 * capture is one tuning.
 *
 * nr_scan_begin() returns 0, or -1 with `problem` saying why not.
 * nr_scan_step() does what there is to do now, one look at most, and returns 1
 * if there was anything; `ended` is a capture's end. With a look to search it
 * takes up to a third of a second beside a receiver, and it never waits for
 * samples. What was found stays when a scan ends early.
 */
int nr_scan_begin(struct app *app, const struct nr_band *band);
/* The same for one frequency of the band, by its number. */
int nr_scan_begin_at(struct app *app, const struct nr_band *band, int gscn);
int nr_scan_step(struct app *app, int ended);
int nr_scan_running(const struct app *app);
void nr_scan_stop(struct app *app);
/* Whether there is anything to press Scan for: a receiver that reaches the
   band, or a capture in it at a rate a scan takes. */
int nr_scan_can_start(const struct app *app, const struct nr_band *band);

/* The 5G view, which borrows the tuning and the rate. nr_view_stop() is its
   Stop button: it leaves the receiver on what was found. Between scans it
   looks at one cell twice a second: the strongest, or the entry of the scan's
   list nr_show_cell() was told, which returns -1 when it cannot. */
const struct nr_band *nr_view_band(const struct app *app);
/* The bands this receiver reaches, by number; none for a recording. */
int nr_view_bands(const struct app *app, int out[NR_BANDS_MAX]);
int nr_show_cell(struct app *app, int entry);
void enter_nr(struct app *app, double now);
void leave_nr(struct app *app);
void nr_view_stop(struct app *app);
void update_nr(struct app *app, int ended);
struct nr_view_context;
void nr_view_context_from(const struct app *app, struct nr_view_context *out);

/*
 * The WiFi view, which borrows the tuning and 20 MS/s.
 *
 * wifi_listen_to() goes to a channel, or returns -1 with `app->wifi.problem`
 * saying why not. update_wifi() hears what the ring has, about 50 ms at most,
 * and returns how many pairs that was: 0 is that there are no more yet.
 */
int wifi_listen_to(struct app *app, int channel);
int wifi_listening(const struct app *app);
/* Why this receiver or this capture is no good for WiFi, or empty. */
const char *wifi_refusal(const struct app *app, char *out, size_t cap);
/* The channels there are to pick from, into `out` unless it is NULL. */
int wifi_view_channels(const struct app *app, int *out);
/* The same of one band. The scan walks the band of the channel listened to,
   and wifi_listen_to_band() goes to the last one chosen in the other. */
int wifi_band_channels(const struct app *app, enum wifi_band band, int *out);
int wifi_listen_to_band(struct app *app, enum wifi_band band);
/* The walk along them all. wifi_scan_step() is for a script: a view's is in
   update_wifi(), which also goes back after it. */
int wifi_scan_begin(struct app *app);
int wifi_scan_running(const struct app *app);
size_t wifi_scan_step(struct app *app);
void wifi_scan_stop(struct app *app);
void enter_wifi(struct app *app, double now);
void leave_wifi(struct app *app);
/* End a walk, and back to the channel. */
void wifi_view_stop(struct app *app);
size_t update_wifi(struct app *app);
void wifi_free(struct app *app);
struct wifi_view_context;
void wifi_view_context_from(const struct app *app, double now,
                            struct wifi_view_context *out);
/* Write the frame log to captures/, and say where in `app->wifi.notice`. */
int wifi_save_log(struct app *app, char *error, size_t cap);
/* Whether the receiver is on LTE's 1.92 MS/s grid, which is the one thing
   that has to be true before any of it works (ADR-0014). */
int lte_on_grid(const struct app *app);
struct lte_view_context;
void lte_view_context_from(const struct app *app, double now,
                           struct lte_view_context *out);
/* The whole-cell rate (ADR-0030). A step takes one block and returns what it
   settled of the current cell, one way or another: its SIB1, what it says about
   5G, both together or neither. */
#define LTE_SETTLED_SIB1 1
#define LTE_SETTLED_NR 2
int lte_sib1_step(struct app *app);
/* Asked when no block came: whether a read has to be given up because none
   does. What that settled when the rate went back for it, -1 when it would not
   go. */
int lte_sib1_unstick(struct app *app);
int lte_sib1_give_back(struct app *app);
void lte_sib1_let_go(struct app *app);
struct lte_sib1_samples lte_sib1_samples_of(const struct app *app);

/*
 * The Settings panel, without the drawing: seed the staged set from what is
 * applied, and commit it.
 *
 * `settings_apply()` returns 0, or -1 with the reason in `app->set.error` --
 * the same sentence the panel's own line shows.
 */
/*
 * The receiver transaction over this application's state, built one way.
 *
 * `retune_receiver()` and the Settings panel both change what the receiver is
 * doing, and both used to construct their own sequence -- which is how the
 * Settings panel came to move the tuning without advancing the generation
 * ADR-0027 publishes. One constructor, so there is one transaction.
 */
struct receiver_runtime runtime_over(struct app *app);

void open_settings(struct app *app);
/* Forget everything staged, a lock included. Nothing applied moves. */
void settings_cancel(struct app *app);
/* Stage a typed correction: applied for this run and never recorded. */
void settings_stage_ppm(struct app *app, double ppm);
/* Stage a locked calibration's suggestion, which Apply will also record.
   Returns -1 and stages nothing when no lock stands. */
int settings_stage_lock(struct app *app);


/*
 * Whether a locked calibration's correction was written down once the
 * receiver took it. Only CALIBRATION_SAVED is on disk; the rest are in force
 * for this run only.
 */
enum calibration_save_result {
    CALIBRATION_SAVED = 0,
    CALIBRATION_NOBODY,        /* no receiver identity, or no site */
    CALIBRATION_SITE_CHANGED,  /* the site is not the one it was staged at */
    CALIBRATION_NOT_WRITTEN    /* the configuration would not save */
};
/* That result as the end of a sentence, for every reader of it. */
const char *calibration_save_text(enum calibration_save_result result);
/* Copy the standing lock out. Returns -1 when the gate is not satisfied. */
int calibration_lock_take(const struct app *app,
                          struct calibration_lock *out);
/* Everything that follows a receiver taking `lock->ppm`: the log line, which
   reference is now valid, the health indicator, the residuals started over,
   and the correction recorded for this receiver and site. Applying in Settings
   ends here. `was` is what it replaced. */
enum calibration_save_result calibration_lock_applied(
    struct app *app, const struct calibration_lock *lock, double was);
/* What follows the correction moving from `was` to anything but a lock's:
   the indicator is no longer backed by a tone, and residuals measured against
   the old one are dropped. */
void calibration_correction_moved(struct app *app, double was);
/* Start the residuals over, because the correction they were measured
   against is no longer the one in force. */
void calibration_restart_residuals(struct app *app);
void open_calibration(struct app *app);
void close_calibration(struct app *app);
/* Measure against what the tab is pointed at, until it is stopped. */
int start_calibration(struct app *app);
/* The GPS's half of starting and of a block's work (gps_calibration.c). */
int start_gps_calibration(struct app *app);
void update_gps_calibration(struct app *app);
/* One line of the debug log for a residual just recorded. */
void calibration_log_measure(const struct app *app);
/* Ends a measurement or either reference scan, and returns the tuning and the
   rate that were borrowed for it. */
int calibration_stop_measuring(struct app *app);
/* Find a reference, measure it, and check it against a second one. */
int calibration_search(struct app *app);
/* Show where the machine is, in a search or on a channel somebody named. A
   search's answer is stable only once it is over: before that a second
   reference may still refuse it. */
void calibration_follow(struct app *app,
                        const struct startup_session *s);
/* Choosing the reference (calibration_reference.c). Each drops what was being
   measured, opens calibration if it is not open, and returns -1 with the
   reason in `cal.status`. `technology` is an enum calibration_technology; a
   channel of 0 is that technology's default. */
int calibration_measure_on(struct app *app, int technology, int channel);
int calibration_scan_gsm(struct app *app);
int calibration_scan_lte(struct app *app, int band_number);
void calibration_select_technology(struct app *app, int technology);
void calibration_select_channel(struct app *app, int arfcn);
/* How many 4G bands this receiver can reach, and the receiver-borrow the
   measurement and the band scan looking for one share -- both read by the
   overlay's drawing as well as by the machine, so neither is static. */
int calibration_borrow(struct app *app, int *acquired);
int settings_apply(struct app *app);
/* Put both overlays away, giving back a receiver a measurement had. Returns
   -1 when it would not come back, and leaves the calibration open. */
int close_overlays(struct app *app);
/* Which band the scan's picker has selected, or NULL when the receiver
   reaches none -- a capture. Read by the drawing and by the scan alike. */
const struct lte_band *selected_band(const struct app *app);
/* Put the receiver in the selected band, start and stop a scan, and take the
   cell a row names. The input handler drives all four; none of them draws. */
void park_in_band(struct app *app);
int scan_start(struct app *app, enum lte_scan_purpose purpose, double now);
void scan_stop(struct app *app);
void scan_select(struct app *app, int row);
void lte_show_cell(struct app *app, int pci);

/*
 * One block: convert it, measure it, and say whether a spectrum came out.
 * `fft_size` is the caller's choice -- see `frame_advance.h`. Defined in
 * `app_runtime.c`.
 */
int process_block(struct app *app, double now, int fft_size);
/* What size the screen wants the spectrum measured at -- the Scope's
   resolution stepper, but only while the Scope owns the spectrum. A question
   about presentation, handed to `process_block()` rather than looked up
   inside it; `headless` and `server` answer it without a screen. */
int scope_requested_fft_size(const struct app *app);
/* The one global the program has, read through a function so it stays one. */
int stop_requested(void);
/* The band survey as a script sees it: sweep, then print the candidates to
   stdout, one per line. src/runtime/survey_report.c. */
int survey_report_run(struct app *app);
/* The run itself, `headless` and `web` both. src/app/headless_run.c. */
int run_headless(struct app *app);
/* The receivers this machine has, as the backend enumerates them. */
int list_devices(void);
/* Which basename and technology a `--record` on the command line means. */
void cli_record_labels(const struct options *options, const char **basename,
                       const char **technology);

/* --- The Scope's per-block data: the peak's decay --- */

void decay_spectrum_peak(struct app *app, double now);

/* --- The GSM band scan's per-block step --- */

void update_scan(struct app *app);

/* --- A GPS's pulse, or the LTE scan of the Calibration tab, block by block. A
       channel is measured by update_startup(). --- */

void update_calibration_measurement(struct app *app);
void update_drift_check(struct app *app, int have_block);
/* After each look at the receiver's clock: whether the GPS's pulse still
   agrees with the correction in force. Tunes nothing. */
void update_pulse_drift(struct app *app, double now);

/* Look at the receiver's clock and GPS if it is time to, and keep what they
   said. `open_gps()` shows it over whatever is up and stops none of it; -1 on
   a receiver with no GPS. */
void update_gps(struct app *app, double now);
int open_gps(struct app *app);
/*
 * Give up a re-check under way and give the receiver back, leaving the health
 * indicator as it was found. Before anything else moves the receiver: the
 * re-check borrows on top of whatever screen is up, so until it lets go that
 * screen cannot return what it borrowed. Nothing under way is not a failure;
 * -1 is a receiver that would not go back.
 */
int drift_check_end(struct app *app);
/* Which band the calibration overlay's 4G arrangement has selected, or NULL.
   Read by the drawing and by the measurement alike, so it lives with the
   measurement. */
const struct lte_band *cal_selected_band(const struct app *app);

/* --- The startup machine's frame step (ADR-0024) --- */

/* Take the receiver and look for a reference. `cross_check` asks a second
   GSM carrier to agree before it locks. Returns -1 with the session's status
   saying why nothing began. */
int startup_begin(struct app *app, int cross_check);
void update_startup(struct app *app, int have_block);
/* Take the receiver where `ev` says, and go on with what the machine makes of a
   refusal. Shared with `--calibrate`, which has no lease. */
void startup_obey(struct app *app, struct startup_session *s,
                  struct startup_session_event *ev);
/* Give the receiver back, whatever happened to the measurement. The form's
   own Cancel and Apply call it too, which is why it is exported. */
void startup_release(struct app *app);

/* --- The survey's per-block step, and the five helpers a click shares
       with it. `survey_session.h` is the machine; these are the adapter. --- */

/* Back to where this owner started, still holding the receiver. The survey
   between sweeps: it has finished walking the band but still owns the right
   to sweep again. */
int receiver_restore_held(struct app *app,
                          const struct receiver_lease_token *token);
/* The crystal error and the correction in force, for a reading's origin. */
/*
 * This receiver's own reference error and the correction in force -- the two
 * numbers `reading_origin.h` needs, and it needs two.
 *
 * One function because both survey adapters build a `struct survey_block` and
 * the record needs the same pair, and this repository has just spent a ticket
 * on what happens when two copies of a survey fact drift apart.
 *
 * The crystal error is 0 when this receiving setup has never been calibrated,
 * which is a refusal downstream rather than a claim that the receiver is
 * perfect. It is **not** 0 merely because the correction is applied: that was
 * the first version of this and it made the whole measurement unreachable in
 * the shipping program while every unit check stayed green, since the program
 * restores and applies a stored calibration at startup and `calibrated -
 * applied` is then always zero.
 */
struct reading_clock survey_reading_clock(const struct app *app);
/* The four facts a candidate needs, read out of `struct app` once. This is the
   adapter between the application and the survey's contract, so it lives here
   and not in `survey_view_model.c`, which takes plain state. */
void survey_tuning_from(struct survey_record_tuning *out,
                        const struct app *app);
/* What a scripted sweep prints about a confirmation pass. */
void survey_print_confirm_header(void);
void survey_print_confirm_target(const struct survey_confirm_target *target);
void survey_print_confirm_summary(const struct survey_session *ss);
/* The range fields' own spelling of a frequency, and two predicates the view
   and the step share. */
void survey_format_hz(char *text, size_t size, hertz hz);
void survey_history_refresh(struct app *app);
double survey_bin_hz(const struct survey_view *s, int bin);
/* The receiver's own lifecycle, called by `main()`: open and configure the
   device or the capture, and install the handlers that stop a long run. */
/* Whether the receiver's worker is still inside a read, and whether it has
   finished -- what a shutdown waits on. */
int worker_is_reading(struct app *app, int *done);
/* Switching screens. Both retune -- leaving the GSM view restores the tuning
   it borrowed, entering the survey borrows the receiver -- so they are
   application layer, and a Viewer command reaches them. */
void set_tab(struct app *app, int new_tab, double now);
void set_decode(struct app *app, int kind, double now);
/* Both, for a decode view asked for by itself. */
void show_decode(struct app *app, int kind, double now);
int configure_receiver(struct app *app);
int start_acquisition(struct app *app);
int stop_acquisition(struct app *app);
int open_capture(struct app *app);
int install_signal_handlers(struct app *app);

/* Arriving on the survey tab and leaving it. Called by `set_tab()`, which is
   application layer. */
void view_survey_enter(struct app *app, double now);
void view_survey_leave(struct app *app);
int survey_start(struct app *app, double now);
/* Write the finished sweep to surveys/ and fold it into the site history, and
   commit the site/antenna fields to the config. The browser's `survey
   save`/`site`/`antenna` commands and a scripted `--survey-save` reach the one
   copy (ADR-0012). */
void survey_save_sweep(struct app *app);
/* A sweep under way starts again, and a confirmation pass is given up: what
   they heard belongs to the setup being left. `now` is the caller's clock.
   Returns -1, with nothing changed and the reason in the session's status,
   when a drift re-check would not give the receiver back. */
int survey_commit_installation(struct app *app, double now);
/* The same for whatever is under way, on its own. While Calibration has the
   receiver nothing moves it: the sweep is emptied and the rest waits. */
void survey_start_over(struct app *app, double now);
/* Take this site's correction from before ADR-0018 as this receiver's, save it
   and apply it. Returns -1 for nothing done; `cal.status` says either way. */
int claim_correction(struct app *app);
void survey_clear(struct survey_view *s);
void survey_load_installation(struct app *app);
struct survey_block survey_block_of(struct app *app);
void survey_obey(struct app *app, const struct survey_session_event *event);
void survey_confirm_if_asked(struct app *app, double now);
int survey_strongest(const struct survey_view *s, int rank);
void survey_select(struct app *app, int index, double now);
/*
 * Where a selected candidate goes next (survey_handoff.c). The browser's
 * `survey around|back|waterfall|inspect` end here; -1 means it was not done,
 * and the session's status line says why.
 */
int survey_sweep_around(struct app *app, double now);
/* Sweep a part of what was swept, keeping the whole for survey_sweep_back(). */
int survey_sweep_zoom(struct app *app, const char *from, const char *to,
                      const char *dwell, double now);
int survey_sweep_back(struct app *app);
int survey_open_waterfall(struct app *app, double now);
int survey_inspect(struct app *app, double now);
/*
 * The survey's controls, as a browser asks for them (survey_controls.c). Each
 * returns 0, or -1 with the reason in `error`. What moves the receiver acts only
 * while the Survey is the screen that is up; saving, naming a site or an
 * antenna, and stopping a watch act from any.
 */
enum survey_control_what {
    SURVEY_CONTROL_SWEEP,
    SURVEY_CONTROL_ASK,
    SURVEY_CONTROL_WATCH
};
int survey_control_sweep(struct app *app, const char *from, const char *to,
                         const char *dwell, double now, char *error,
                         size_t cap);
int survey_control_select(struct app *app, int index, double now, char *error,
                          size_t cap);
int survey_control_ask(struct app *app, double now, char *error, size_t cap);
int survey_control_watch(struct app *app, double now, char *error, size_t cap);
/* Nothing to stop is not a refusal. */
int survey_control_stop(struct app *app, enum survey_control_what what,
                        char *error, size_t cap);
/* An empty `dwell` leaves the one in the field. */
int survey_control_around(struct app *app, const char *dwell, double now,
                          char *error, size_t cap);
int survey_control_zoom(struct app *app, const char *from, const char *to,
                        const char *dwell, double now, char *error,
                        size_t cap);
int survey_control_back(struct app *app, char *error, size_t cap);
int survey_control_waterfall(struct app *app, double now, char *error,
                             size_t cap);
int survey_control_inspect(struct app *app, double now, char *error,
                           size_t cap);
int survey_control_save(struct app *app, double now, char *error, size_t cap);
int survey_control_site(struct app *app, const char *site, double now,
                        char *error, size_t cap);
int survey_control_antenna(struct app *app, const char *antenna, double now,
                           char *error, size_t cap);
/* Set aside the survey a narrowing sweep is about to replace, for
   `survey_sweep_back()`. */
void survey_keep_current(struct survey_view *s);
/* Re-anchor the frequency window on the range fields, when they changed. */
void update_survey(struct app *app, double now, int spectrum_updated);

/* --- FM: the discriminator, the RDS chain, the band scan, the tuning --- */

void update_fm(struct app *app, double now);
/* As above, but `flush` decodes a short final chunk instead of waiting for a
   full one -- what the band scan needs, since a visit is shorter than a
   chunk. */
void update_fm_flush(struct app *app, double now, int flush);
void view_fm_defaults(struct app *app);
/* Retune and start over: everything in the view belongs to one carrier.
   Returns -1 when the receiver would not move. */
int fm_tune(struct app *app, double hz);
/*
 * Walking band II (fm_scan_session.h). Beginning returns -1 with the reason in
 * the scan's status, and does nothing to one that is running.
 */
int fm_scan_begin(struct app *app);
void fm_scan_stop(struct app *app);
void update_fm_scan(struct app *app, double now, int have_block);
/* Put the receiver in band II when the view is opened. */
void enter_fm(struct app *app, double now);
/* A scan moves the receiver, so it ends when its view is left or a calibration
   opens over it. */
void leave_fm(struct app *app);

#endif
