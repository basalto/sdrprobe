#ifndef APP_H
#define APP_H

#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#include "runtime/acquisition.h"
#include "runtime/signal_pick.h"
#include "core/band_plan.h"
#include "runtime/config.h"
#include "runtime/site_history.h"
#include "core/survey_carrier.h"
#include "core/survey_confirm.h"
#include "tech/adsb_dsp.h"
#include "tech/gsm_bcch.h"
#include "tech/gsm_dsp.h"
#include "tech/lte_dsp.h"
#include "tech/lte_remove.h"
#include "tech/lte_stats.h"
#include "tech/lte_mib.h"
#include "tech/lte_scan.h"
#include "tech/nr_scan.h"
#include "tech/nr_watch.h"
#include "runtime/receiver_lease.h"
#include "runtime/options.h"
#include "tech/gsm_session.h"
#include "tech/tetra_session.h"
#include "tech/lte_session.h"
#include "tech/lte_sib1_session.h"
#include "tech/adsb_session.h"
#include "tech/fm_session.h"
#include "runtime/installation.h"
#include "runtime/device_backend.h"
#include "runtime/gps_reference.h"
#include "runtime/receiver_clock.h"
#include "core/sdr_dsp.h"
#include "runtime/receiver_runtime.h"
#include "core/signal_frame.h"
#include "core/signal_findings.h"
#include "core/survey_sweep.h"
#include "runtime/survey_session.h"
#include "runtime/startup_session.h"


/*
 * The application's shared state.
 *
 * Acquisition now owns its own (struct acquisition, in acquisition.h). What
 * is left here is still one record every view reads, so the view files are an
 * organisation of that coupling rather than modules in their own right.
 *
 * One exception is worth naming, because it used to be nine: no view stores
 * the tuning it means to put back. `struct receiver_lease` below owns every
 * temporary borrowing of the receiver, each owner holds a token rather than a
 * frequency, and receiver_lease.h is the rule they unwind by.
 */
/* GSM900_BASE_HZ and GSM900_ARFCN_SPACING_HZ were here, which meant a module
   wanting the channel grid had to include the whole of the application's
   state to get it. They are in gsm_dsp.h now, beside gsm_downlink_hz(), which
   is the map they are the arithmetic of. */

/*
 * The calibration overlay's own state: the GSM 900 channel calibration, the
 * band scan that feeds it, and the periodic drift re-check. One struct because
 * they are one screen -- the scan picks a channel, calibration measures it,
 * and the drift check re-measures it later.
 *
 * The calibration_ prefix is dropped inside here; it was only ever there to
 * separate these from everything else in struct app.
 */
/*
 * The band scan's own state: where the sweep started, how wide each step is,
 * and the frequency to restore when it finishes.
 *
 * It shares nothing with the calibration it feeds. Choosing a channel goes
 * through calibration_select_channel(); the results the GSM view reads --
 * per-channel power and BCCH confidence -- stay in struct app, because two
 * screens read them.
 */
/*
 * Sub-views of the Decode tab, selected by number keys like the Scope views.
 *
 * The order is the key order and the order the labels are drawn in, so the
 * three cannot drift apart. ADS-B is first, and so is the zero-initialised
 * default, which is the one that agrees with the receiver: nothing has been
 * tuned yet at startup, and the default tuning is 1090 MHz.
 */
/*
 * The Decode tab's screens, in the order they are offered.
 *
 * The order is load-bearing: the header draws the row from this enum's values,
 * so the numbers a reader presses are these positions. FM leads because it is
 * the one that always has something to show here -- broadcast is on the air
 * every hour of every day, where a GSM capture needs a cell within reach of
 * wherever the receiver is and ADS-B needs an aircraft overhead.
 */
enum decode_kind {
    DECODE_FM,
    DECODE_ADSB,
    DECODE_GSM,
    DECODE_LTE,
    DECODE_NR,
    DECODE_TETRA,
    DECODE_SRD
};
/* What the ADS-B view decides -- the log row, which frame the charts are
   drawn from, and the funnel -- is in a header the checks can reach. */
#include "tech/adsb_analysis.h"
#include "tech/tetra_dsp.h"
#include "tech/tetra_sync.h"
#include "model/srd_view_model.h"
#include "model/tetra_view_model.h"
#include "tech/fm_dsp.h"
#include "tech/fm_scan.h"
#include "tech/rds.h"
#include "tech/srd_dsp.h"
#include "tech/srd_frame.h"
#include "tech/srd_session.h"

/*
 * Walking band II.
 *
 * Two passes, for the reason fm_scan.h sets out: a coarse sweep says where
 * the carriers are and only those get the quarter second a pilot needs. The
 * state is one struct because it is one activity -- which pass, how far
 * through it, and what has been found.
 */
#define FM_SCAN_MAX_FOUND 48

struct fm_found_station {
    int channel;                /* index into the 100 kHz raster */
    double frequency_hz;
    float power_dbfs;
    int stereo;                 /* a pilot: the station is broadcasting in
                                   stereo, since one is sent for no other
                                   reason */
    int rds;                    /* groups arrived */
    int pi_valid;
    uint16_t pi;
    char ps[9];                 /* empty unless a whole name repeated */
};

struct fm_scan {
    int running;
    int sweeping;               /* pass one: the coarse spectrum sweep */
    int step;
    struct fm_scan_plan plan;
    double step_started_at;
    float power[206];           /* one per channel of the raster */
    struct fm_found_station found[FM_SCAN_MAX_FOUND];
    int found_count;
    int visiting;               /* pass two: which candidate */
    /*
     * Pass three: back to the ones that answered, for long enough to read
     * their name. Only those -- a name costs seconds where deciding whether
     * there is RDS at all costs under one, so spending it on every carrier
     * would turn a scan of band II into a scan of the whole tuner.
     */
    int naming;
    int naming_pass;            /* pass two is done; this one is running */
    /* Band II is walked in thirteen tunings and then revisited; this is where
       the operator had the receiver before any of that (receiver_lease.h). */
    struct receiver_lease_token lease_token;
    char status[160];
};

/*
 * FM broadcast, and what a station's RDS says about it.
 *
 * The one decode view here that cannot work a block at a time. The pilot loop
 * needs a quarter of a second before it may be believed -- four blocks at the
 * house rate -- and the symbol clock, the subcarrier phase and the bitstream
 * all run continuously through a block boundary. So the front end is kept
 * across blocks rather than rebuilt from each, which is the whole reason this
 * state lives here instead of on a stack somewhere.
 *
 * What is kept across blocks is the *baseband*, not the bits, and that
 * distinction cost an afternoon. Soft bits are only meaningful relative to a
 * symbol grid and a subcarrier axis, and both are worked out from whatever
 * span they are worked out over: a block's worth of baseband is 77 symbols
 * that do not begin on the previous block's grid, and the axis carries a 180
 * degree ambiguity that the differential decode absorbs happily within one
 * run and not at all across a join. Bits decoded per block and then
 * concatenated look perfect and synchronise to nothing -- 2020 of them gave
 * zero groups where the same capture decoded offline gives eighteen.
 *
 * So the window holds complex baseband, one timing search and one axis are
 * done over the whole of it, and the result is bit-for-bit what the offline
 * decode of the same span produces. The view and a script cannot disagree
 * about what a station said, because they are running the same function over
 * the same samples.
 */
/* Half a second of sound. Enough to ride out the jitter between a block
   arriving and the next, and short enough that what is heard is
   what the receiver is on rather than where it was. */
#define FM_AUDIO_RING 32768
/* How much of it the charts keep: enough for two windows of the transform,
   which at 50 kHz is about a tenth of a second -- long enough to average and
   short enough to still be what is happening now. */
#define FM_AUDIO_TRACE 4096

struct fm_view {
    /* The RDS decode: the front end, the baseband accumulator, the chunking,
       the bits and the station (fm_session.h). The sound and the chart spectra
       stay below, because neither is a decode. */
    struct fm_session session;

    struct fm_audio audio;
    /* The last block's sound, left and right by turns, for a Viewer that may
       be listening to it. */
    int16_t block_audio[FM_AUDIO_RING * 2];
    size_t block_audio_frames;
    /*
     * The most recent audio, as floats, for the two charts that draw it. Kept
     * whether or not anything is playing: the charts say what *would* be
     * heard, and a chart that only works once a button has been pressed is a
     * chart that answers the question after it stops being asked.
     */
    float audio_trace[FM_AUDIO_TRACE];
    size_t audio_trace_count;
    float audio_spectrum[FM_MPX_SPECTRUM_BINS];
    size_t audio_spectrum_bins;
    double audio_spectrum_bin_hz;

    /* The multiplex spectrum the charts draw, refreshed a few times a second
       rather than per block: it averages 32 windows and nobody reads a chart
       at sixty frames a second. */
    float spectrum[FM_MPX_SPECTRUM_BINS];
    size_t spectrum_bins;
    double spectrum_bin_hz;
    double spectrum_at;

    /* The timing search's own answer, kept so the chart can show how clearly
       the winning offset won -- a peak barely above its neighbours is a
       symbol clock about to slip. */
    float timing_energy[FM_RDS_SAMPLES_PER_SYMBOL];

    struct fm_scan scan;
};
/* The SCH decode is reported as it comes off the burst; the running memory
   kept to notice a decode that cannot be right is in gsm_continuity.h, where
   it can be checked. It flags, it never substitutes. */
#include "tech/gsm_continuity.h"

/* Calibration-health indicator states. UNKNOWN must be 0 (zero-initialised). */
enum cal_health {
    CAL_HEALTH_UNKNOWN = 0, /* grey: never GSM-calibrated, or PPM changed manually */
    CAL_HEALTH_GOOD,        /* green: applied PPM backed by a stable FCCH lock */
    CAL_HEALTH_DRIFT,       /* red: a periodic re-check found drift */
    CAL_HEALTH_CHECKING     /* amber: a re-check is in progress */
};
/* Phases of one background drift re-check. */
enum drift_phase {
    DRIFT_IDLE = 0,
    DRIFT_SETTLE,
    DRIFT_MEASURE
};
/* The tabs, and which of them owns the spectrum. */
#include "runtime/screen.h"

struct band_scan {
    int running;
    int step;
    double step_started_at;
    struct scan_plan plan;      /* how the downlink is covered, in scan_plan.h */
    /*
     * What the sweep measured, per ARFCN: the channel's power, and how
     * confident the FCCH tone detector is that it carries a BCCH.
     *
     * Measurements, which is why they belong here rather than beside the
     * drawing -- the same argument the survey's snapshot settled
     * (`survey_session_keep()`, ticket 04).
     *
     * Indexed by ARFCN directly, so index 0 is unused and the bound is
     * scan_plan.h's own `SCAN_ARFCN_LAST` rather than the bare 125 these were
     * declared with.
     */
    float power[SCAN_ARFCN_LAST + 1];
    float bcch_conf[SCAN_ARFCN_LAST + 1];
    /*
     * Pick the best BCCH when this scan finishes, rather than leaving the
     * reader on a chart.
     *
     * A scan option and not a flag of the GSM view's, even though the GSM
     * view is the only thing that sets it: it changes what the scan does when
     * it ends, so the scan is what has to know. The same shape as
     * `gsm_session.options`, which the view sets and the decode obeys.
     */
    int autoselect;
    /* Borrowed from whatever the GSM view had tuned, and given back to it --
       not to whatever was on screen before GSM (receiver_lease.h). */
    struct receiver_lease_token lease_token;
};

/* What a calibration measures against, as `technology` below holds it. */
enum calibration_technology {
    CALIBRATE_ON_GSM = 0,
    CALIBRATE_ON_LTE = 1,
    CALIBRATE_ON_GPS = 2
};

struct calibration {
    float workspace[SDR_DSP_FFT_SIZE];
    int running;
    int band;
    char channel[16];
    int channel_length;
    uint32_t tune_hz;
    double measured_hz;
    double offset_hz;
    float peak_dbfs;
    float floor_dbfs;
    float prominence_db;
    double started_at;
    /* What the gate weighs, in the source's own terms: a tone's confidence, a
       cell's correlation, or 1 while a GPS's pulse may be believed. */
    float reference_quality;
    /* Which source the residuals came from, the ring of them, and whether the
       gate is satisfied -- all in calibration_gate.h, where it can be
       checked. */
    struct calibration_tracker track;
    /* The receiver, while a measurement or the band scan looking for one owns
       it. One claim covers both: they are phases of one borrowing, and Back
       ends whichever is running (receiver_lease.h). */
    struct receiver_lease_token lease_token;
    double suggested_ppm;

    int open;                      /* the Calibration tab is up */
    int technology;                /* enum calibration_technology */
    uint32_t expected_hz;          /* the carrier being measured against */
    /*
     * What the overlay's status line says.
     *
     * The overlay's, and only since this ticket: `retune_receiver()` and the
     * two beside it wrote all their failures here from every screen in the
     * program, prefixed "Calibration", so the reason a survey step or an FM
     * retune failed arrived on this line. That is `app->receiver_error` now,
     * and the two paths here that used to depend on the shared buffer quote
     * it deliberately.
     */
    char status[160];

    /* What each reference last measured, and whether it is worth trusting.
       They measure one crystal: when they agree the correction is worth
       trusting, and when they do not that is the most useful thing any of
       them has said. */
    int gsm_valid;                 /* an FCCH-backed GSM calibration exists */
    double gsm_ppm;                   /* PPM applied at calibration */
    int gsm_arfcn;                 /* channel, for the notice text */
    uint32_t gsm_expected_hz;      /* calibrated carrier */
    uint32_t gsm_tune_hz;          /* receiver center used for the re-check */
    int lte_valid;
    int lte_earfcn;
    double lte_ppm;                   /* what the LTE reference suggested */
    int gps_valid;
    double gps_ppm;
    struct gps_reference gps;      /* the pulse a calibration is timing */
    int lte_band;                  /* which band the 4G scan will walk */
    int lte_scanning;              /* a calibration-driven band scan is up */
    int searching;                 /* Auto: `startup.session` is looking for a
                                      reference and measuring it */

    /* The health indicator and the background re-check that feeds it. */
    int auto_drift;                /* Settings toggle: enable periodic re-check */
    int drift_health;              /* enum cal_health */
    int drift_phase;               /* enum drift_phase */
    char drift_notice[160];
    int drift_health_prev;         /* restored if a re-check is inconclusive */
    double drift_ppm;              /* last measured residual drift */
    double drift_last_check_at;    /* the last attempt: when the next is due */
    double drift_checked_at;       /* the last to reach a verdict, which is
                                      what a reader is told */
    double drift_phase_started_at;
    /* The automatic drift check's own claim. It interrupts whatever decode
       view is on screen, so it nests inside that view's -- and it never runs
       while calibration is open, so it is not a third level inside this. */
    struct receiver_lease_token drift_token;
    double drift_recent_ppm[DRIFT_RECENT];
    int drift_recent_count;
    /* What the GPS's pulse last said of the crystal. The crystal and not the
       residual, so a correction changing leaves them standing. */
    struct gps_reference pulse;
    double pulse_crystal_ppm[PULSE_DRIFT_RECENT];
    int pulse_count;               /* ever; the ring holds the last of them */
};

/*
 * A stable lock's result, copied out of the calibration that measured it.
 *
 * A copy, because a browser stages it on one screen and applies it on
 * another, and the tracker may have moved on, or been reset, in between.
 * `valid` is the only thing that says a correction was measured: a number a
 * reader typed can equal the suggestion and is still not a measurement
 * (`web-visualization/18`).
 */
struct calibration_lock {
    int valid;
    double ppm;
    int source;                    /* enum calibration_source */
    int channel;                   /* ARFCN or EARFCN, by `source` */
    uint32_t expected_hz;
    uint32_t tune_hz;
    int measurements;
    double sem_ppm;
    /* The site in force when it was staged. A correction belongs to a receiver
       *and* a site (ADR-0018), and the site can change before Apply. */
    char site[INSTALLATION_ID_MAX];
};

/*
 * What the Settings panel is holding while it is open: the text being
 * typed and which control has focus. Applying it writes through to the
 * applied_* fields; until then this is the panel's own draft.
 */
struct settings_panel {
    int open;                      /* the Settings tab is up */
    /*
     * What went wrong applying the draft, on the panel's own line.
     *
     * The panel's, and only since ticket 08's follow-up: the acquisition
     * lifecycle wrote here too -- "Acquisition is already running", "Cannot
     * block worker signals", "Could not join acquisition worker" -- from
     * `start_acquisition()` and `stop_acquisition()`, which every retune and
     * every rate change go through. The headless startup read it back for its
     * "Cannot start acquisition" line, with a fallback to "unknown" that was
     * the tell. Those are `app->receiver_error` now, the same split ticket 07
     * made for `calibration_status`.
     */
    char error[160];
    /* PPM is the only text field here. The centre frequency was beside it
       until the Scope header grew one, and a value with two homes has two
       parsers. */
    char ppm[16];
    /* Where the PPM above came from, when that was a locked calibration.
       Anything typed into the field clears it. */
    struct calibration_lock staged_lock;
    /* What the last Apply did with the correction: saved, or this run only.
       Empty when it changed none. */
    char notice[160];
    int gain_choice;
    int remove_dc;
    int auto_drift;       /* Settings-panel working copy */
    /* Which transform size the Scope's two frequency charts use. An index
       into sdr_dsp_fft_choice, working copy until Apply. */
    int fft_choice;
};

/*
 * The ADS-B screen's own state: the decoder's position-pairing cache and
 * the newest-first log of messages it has recovered.
 */
struct adsb_view {
    /* The decode: the demodulator, its even/odd pairing cache, this block's
       messages, the funnel and the traces the charts draw
       (adsb_session.h). */
    struct adsb_session session;
    struct adsb_log_entry log[ADSB_LOG_CAPACITY]; /* newest first */
    int log_count;

    /* Whether the reader has pinned the last frame that passed. */
    int hold_last_good;
    struct receiver_lease_token lease_token;
};

/*
 * The TETRA decode screen's own state.
 *
 * Stateless per block underneath: a TETRA downlink is continuous and this base
 * station puts a synchronization burst in every timeslot, about seventy a
 * second, so a block carries several and there is nothing to accumulate across
 * blocks. What is kept here is the last identity read, the totals behind it,
 * and enough of the last block to draw.
 */
struct tetra_view {
    /*
     * Whether the last block could be decoded at this rate at all.
     *
     * The channel filter decimates by a whole number or not at all, so a run
     * at the wrong rate reads nothing for a reason that has nothing to do with
     * what is on air. `tetra_session_feed()` has always said so in its event
     * and the headless path has always printed it; the screen threw the event
     * away, so a wrong rate and an empty band looked identical
     * (`web-visualization/07`).
     */
    int rate_unsupported;
    /* The decode: identity, lock, counters and the last block's symbols. It
       takes samples and gives back events (tetra_session.h). */
    struct tetra_session session;
    /* What the charts are drawn from: the last block's phase steps as points
       on a circle, and how much of each 255-symbol slot repeated. Derived from
       the session's symbols each block, because a point on a circle is a
       drawing and not a decode. */
    float point_x[TETRA_MAX_SYMBOLS];
    float point_y[TETRA_MAX_SYMBOLS];
    int point_count;
    float profile[TETRA_SLOT_SYMBOLS];
    int profile_valid;
    int profile_fixed;
    struct tetra_log_entry log[TETRA_LOG_CAPACITY];   /* newest first */
    int log_count;
};

struct srd_view {
    int auto_save_staging;
    double last_auto_save_time;
    enum srd_manchester_polarity polarity;
    struct srd_session session;
    struct srd_log_entry log[SRD_LOG_CAPACITY];
    int log_count;


    /* Held while this view has borrowed the receiver's tuning, the same
       shape as struct gsm_view's and struct lte_view's -- so entering and
       leaving the view can retune to 434 MHz and restore what was there
       before without another view's return refusing out of turn. */
    struct receiver_lease_token lease_token;
};

/*
 * The LTE decode screen's own state: the cell the synchronisation signals
 * found, and the Master Information Block behind it.
 *
 * Both are kept rather than replaced each block, because a cell that is found
 * and then missed for a second is worth still showing -- with `age` saying so
 * -- and because the block is broadcast once per frame while a sample block
 * covers seven. The counters are the honest record of how often each stage
 * actually succeeded, which is the difference between a marginal cell and a
 * strong one.
 */
/* One cell a scan found, and enough about it to be worth listing. */
/*
 * A walk along a band's channels, looking for a cell at each.
 *
 * It has to tune to every one of them -- see lte_scan.h for why -- so it is
 * slow enough that the reader watches it happen, which is why the results
 * accumulate in a list rather than being replaced, and why the list is what
 * gets picked from rather than a single winner being chosen for them. The GSM
 * scan hands back one ARFCN; this hands back everything it saw.
 */
/* What a band scan is run for: a carrier to measure against, or to say whose
   each cell is as well. */
enum lte_scan_purpose {
    LTE_SCAN_FOR_CARRIERS,
    LTE_SCAN_FOR_OPERATORS
};

struct lte_band_scan {
    int running;
    int band;                   /* index into lte_band_at() */
    int candidate;              /* how far along the order */
    int total;
    double step_started;
    /* When the scan last ran. Calibration, and any other tab, holds it still
       for as long as it is open. */
    double last_ran;
    int settled;                /* past the tuner's settling time */
    struct lte_scan_looks looks;    /* what this one has said so far */
    struct lte_found_cell found[LTE_SCAN_MAX_FOUND];
    int found_count;
    int selected;               /* the row the reader picked, -1 for none */
    /*
     * The confirmation pass, which runs once the sweep has walked the band:
     * every entry above is revisited and asked again, and one that does not
     * repeat its identity is dropped. `confirming` says the pass is under
     * way, `confirm_index` which entry is being revisited, and
     * `confirm_total` how many there were when it began, and any listed beside
     * them since -- the list shortens as entries fail, so it cannot be
     * recovered afterwards, and the caption needs it to say how far along the
     * pass is.
     */
    int confirming;
    int confirm_index;
    int confirm_total;
    int confirm_dropped;
    /*
     * The last pass, which asks whose each cell is (lte_whose_runtime.c), when
     * that is the purpose.
     */
    enum lte_scan_purpose purpose;
    int asking_whose;
    int whose_index;
};

struct lte_view {
    int earfcn;                 /* 0 when the tuning is not on the raster */
    /* The decode itself: the cell, its measurements, the run's statistics and
       the rule that decides when a broadcast is believed. It takes samples and
       gives back events (lte_session.h). */
    struct lte_session session;
    /* Whose cell it is, and the wider rate that takes. The claim is this
       borrowing's own and sits on top of the view's (receiver_lease.h). */
    struct lte_sib1_session sib1;
    struct receiver_lease_token sib1_token;
    uint32_t sib1_tuned_hz;     /* where the borrowing left the receiver */
    struct lte_sib1_work sib1_work;
    struct lte_narrow_run narrow;   /* a wide capture, for the narrow chain */
    struct lte_remainder remainder; /* a block without the cells read */
    /* The identity a scripted run has already printed. The search finds the
       same cell in every block, and a line each would bury the message. This
       is the printer's business, not the decode's, so it stays here. */
    int announced_pci;
    /* And the carrier's other cells it has named, on this tuning. */
    uint8_t announced_here[LTE_PCI_COUNT];
    uint32_t announced_here_hz;

    /*
     * The receiver's tuning and rate before this view took them.
     *
     * LTE is the only view that changes the sample rate, and it has to: its
     * arithmetic is the 1.92 MS/s grid and nothing else will do (ADR-0014).
     * It borrows the receiver the way the GSM view borrows the tuning, and
     * gives both back on the way out.
     */
    /* Where the receiver was and at what rate, before this view took it to
       1.92 MS/s. One snapshot holds both, which is what retires the separate
       cal_return_sample_rate the calibration overlay used to need. */
    struct receiver_lease_token lease_token;

    struct lte_band_scan scan;

    /* What the search saw on its way to the numbers, for the charts. */
    struct lte_trace trace;
};

/* The 5G view: its band scan, the tuning and rate it borrowed, and the one
   cell it looks at between scans. */
struct nr_view {
    struct receiver_lease_token lease_token;
    int band;                /* the number picked, 0 before anybody has */
    struct nr_band_scan scan;
    struct nr_watch watch;
    struct nr_look *look;    /* nr_runtime.c's, for the watch */
    double next_look;
    int elsewhere;           /* the receiver is not on the watched cell */
    int starved;             /* and it is, with no samples coming */
};

/*
 * The GSM decode screen's own state: which channel is being inspected, the
 * last SCH decode and the symbols behind it, and the decode options the
 * feature toggles set.
 *
 * The handoff fields stay in struct app: the scan tells this view which
 * channel to open, and calibration publishes the result this view displays.
 */
/*
 * What the cell has said about itself so far.
 *
 * One System Information message carries some of these and not others -- the
 * identity comes from type 3, its channels from type 1, the neighbours from
 * type 2 -- so they accumulate across blocks rather than being replaced by
 * each. Cleared when the view tunes elsewhere, because then it is a different
 * cell.
 */
struct gsm_view {
    /*
     * The channel being inspected, as a channel number and as its carrier.
     *
     * Two spellings of one fact, always written on the same two lines --
     * `gsm_tune_selected()` and `--arfcn` are the only writers. The number
     * used to be `scan_selected_arfcn` in `struct app`, which named the wrong
     * owner: no scan is involved when the operator picks a channel or when
     * `--arfcn` names one at startup, and a recording's sidecar reads it to
     * say which channel the capture is of.
     */
    int selected_arfcn;         /* 0 = none */
    double selected_hz;         /* carrier of the selected ARFCN (0 = none) */
    /* The tuning this view borrowed on the way in (receiver_lease.h). The
       band scan nests inside it, so the two unwind in order. */
    struct receiver_lease_token lease_token;
    /* The decode itself: what was read, the continuity, the cell, and the
       front-end options. It takes samples and gives back events, and knows
       nothing about who reads them (gsm_session.h). */
    struct gsm_session session;
};

/*
 * The Scope tab's own state. The browser draws the charts and holds the
 * reader's zoom, the scales and the waterfall's history (ADR-0027).
 */
struct scope_view {
    /* The transform size the two frequency charts ask for. Only honoured
       while the Scope owns the spectrum (screen.h); the survey, both band
       scans and calibration always get the default. */
    int fft_size;
};

/*
 * The band survey's own state: the range being swept, the power found across
 * it, the candidates standing above the local floor, and the measurement of
 * whichever one is selected.
 *
 * The sweep's own arithmetic -- how many steps, how many bins, when a step is
 * done, what a measurement adds up to -- lives in survey_sweep.h, with the
 * constants that go with it. What is
 * left here is this view's state and the few numbers only the view uses.
 */
#define SURVEY_SCAN_HALF_SPAN_HZ 2000000.0  /* "scan this frequency" window */

/*
 * Finding a reference and measuring it, for the browser's Auto button and
 * `--calibrate auto`. `struct startup_session` decides; this holds the
 * receiver it borrowed and the retune it is waiting for.
 */
struct startup_view {
    struct startup_session session;

    /* Which of the reachable LTE bands the fall-back would scan. An index
       into view_lte_bands(), not a band number: the list is the receiver's
       and a number that is not on it is not reachable. */
    int band;

    /* The receiver, while the measurement owns it. */
    struct receiver_lease_token lease_token;
    /* Whether the machine's last retune request has been passed to the
       receiver yet, and what it was -- so the adapter can report the tuning
       back exactly once. */
    uint32_t pending_hz;
    uint32_t pending_rate_hz;
    int retune_pending;
};

/*
 * The survey tab: the range as typed, the selection, and the claim on the
 * receiver. The sweep itself is `survey_session.h`'s -- plan, fold,
 * candidates, carriers, verdicts, history marks, watch summary.
 */
struct survey_view {
    struct survey_session session;

    char from[24];
    char to[24];
    char dwell[12];
    /* Where the receiver is and what it is listening with. Edited here and
       written straight back to the configuration, because they describe the
       installation and should still be true next session. */
    char site[CONFIG_VALUE_MAX];
    char antenna[CONFIG_VALUE_MAX];
    /* Where the operator had the receiver before a sweep walked it across a
       band. Held for as long as the view is up, because it still owns the
       right to sweep again; given up for good by "Open waterfall", which is
       a deliberate handoff rather than a forgotten restore. */
    struct receiver_lease_token lease_token;
    /* Nested inside that claim: a confirmation pass walks the receiver across
       the candidates and hands it back to the sweep's tuning, not to whatever
       was on screen before the survey. */
    struct receiver_lease_token confirm_lease_token;
    /* Whether the pass running was asked for on the command line, and so has
       to report on stdout: a verdict nobody can read is a verdict that may as
       well not have been reached (ADR-0012). */
    int confirm_printed;

    /* The correction the receiver had when the survey last tuned it. A sweep
       may not hold two: the halves would read displaced against each other. */
    double heard_ppm;
    /* The setup changed while Calibration had the receiver, so what was under
       way starts over once it is closed. */
    int restart_due;
    /* A drift re-check has the receiver between two sweeps of a watch. */
    int lent;

    int selected;               /* index into the session's peaks, -1 for none */
    /*
     * The spelling of the range a narrowing sweep replaced, so going back can
     * put the fields back the way they were typed. The *measurements* it puts
     * back are the session's (`survey_session_keep()`), because keeping them here
     * is how the restore came to be written twice and broken twice.
     */
    char kept_from[24];
    char kept_to[24];
};

/*
 * A frame is a block, and these two say so in different headers.
 *
 * `SIGNAL_FRAME_PAIRS` cannot be `SAMPLE_BLOCK_PAIRS` directly without
 * `signal_frame.h` including `acquisition.h`, which would drag a worker and a
 * mutex into a module that measures arithmetic. So the number is stated twice
 * and the compiler is made to check it here, where both are visible -- which
 * is the only place that can.
 */
typedef char signal_frame_is_one_block[
    (SIGNAL_FRAME_PAIRS == SAMPLE_BLOCK_PAIRS) ? 1 : -1];


struct app {
    struct scope_view sv;
    struct survey_view survey;
    struct gsm_view gsm;
    struct adsb_view adsb;
    struct tetra_view tetra;
    struct lte_view lte;
    struct nr_view nr;
    struct fm_view fm;
    struct srd_view srd;
    struct settings_panel set;
    struct calibration cal;
    struct startup_view startup;
    struct band_scan bandscan;
    struct acquisition acq;
    struct signal_pick signal;  /* picked off a waterfall, to save or report */
    struct options options;
    /* Antenna and site: what makes one sweep comparable to another, loaded
       once at startup and reported by anything that measures. The file
       format; `installation` below is what decides. */
    struct config config;
    /*
     * The receiving setup -- receiver, site, antenna -- and what has been
     * calibrated for it (installation.h, ADR-0018 and ADR-0022). Views set
     * fields on it and never save: `installation_commit()` writes it, and
     * `survey_commit_installation()` writes a change of site or antenna.
     */
    struct installation installation;
    /* The open source, whatever kind it is: a receiver, a capture, later a
       UHD device. `device_backend.h` owns the handle; nothing here looks at
       it. This was an `rtlsdr_dev_t *`, which is why `<rtl-sdr.h>` used to be
       included by a header every view reads. */
    struct device_session source;
    struct receiver_clock clock;
    FILE *capture;
    int signals_ready;
    int receiver_mode;
    int applied_manual_gain;
    int applied_gain_tenths;
    /* The gain list was here, as a pointer and a count. It is
       `device.gain_list` / `gain_count`, reached through
       `device_gain_option_count()` and `device_gain_option_value()` so a
       continuous range and a discrete list read the same (ticket 06). */
    /*
     * What the receiver is currently doing: frequency, rate and correction,
     * together because they move together.
     *
     * Three loose fields before, and `receiver_runtime.{c,h}` needed them as
     * one thing to roll a failed transition back -- a refusal has to leave
     * all three where it found them, and a rollback over three separately
     * owned fields is three chances to restore two of them. There is still
     * exactly one owner of this fact; grouping it is not a second.
     *
     * Gain and `receiver_mode` are deliberately still loose. Where they
     * belong is `.scratch/deepening/issues/10-*`'s phase 4, and it wants the
     * second receiver first: whether "mode" is a capability, a kind of source
     * or nothing at all is a question a single device cannot answer.
     */
    struct receiver_applied applied;
    /*
     * What this run's samples came out of: the container, its full scale, the
     * tuner's reach, the gain model (device_profile.h). One profile per
     * source -- a receiver run and a file run fill it in differently, and
     * everything that needs to know what a count means asks it rather than
     * assuming eight bits.
     */
    struct device_profile device;
    /* Who borrowed the tuning above, and what they put back when they give it
       up. The truth about where the receiver *is* stays in the two fields
       above; this is only the stack of where it was (receiver_lease.h). */
    struct receiver_lease lease;
    char source_label[320];
    char tuner_label[32];
    struct sigaction old_sigint;
    struct sigaction old_sigterm;

    /*
     * The block, converted and measured -- and nothing else in this struct.
     *
     * These were twenty-odd loose arrays, counters and ready flags here, with
     * `process_block()` writing all of them and every view, overlay, session
     * and headless path reading them directly. The primitives were each
     * checked and their composition was not, which is where the interesting
     * faults are: a peak hold kept across a change of transform size, or a
     * decoder handed the DC-filtered samples instead of the raw ones.
     * `signal_frame.h` owns both the buffers and those decisions now, and
     * `check-signal-frame` reaches them.
     */
    struct signal_frame frame;

    enum active_tab tab;
    enum decode_kind decode;
    float waterfall_lower_dbfs;

    int remove_dc;

    /*
     * Why the receiver last refused, in words, from `retune_receiver()`, the
     * two beside it, and the acquisition lifecycle underneath them.
     *
     * A handoff and not calibration's, which is what it used to be: every
     * screen retunes through one function, and all five of its failure
     * messages were written into `calibration_status` and prefixed
     * "Calibration" -- so a survey step that would not tune, or an FM station,
     * or a Mode S retune, reported its reason into the calibration overlay's
     * status line, on a screen nobody was looking at, describing something
     * that had nothing to do with calibration. The LTE view knew and quoted it
     * by hand to find out why 1.92 MS/s had been refused, which is the tell.
     *
     * `start_acquisition()` and `stop_acquisition()` were writing their
     * failures into `settings_error` for the same kind of reason, which left
     * this buffer *stale* on the path that matters most: `retune_receiver()`
     * stops and restarts acquisition, so a caller quoting this after a failed
     * retune could read a message from something else entirely. One buffer,
     * one meaning.
     *
     * The caller decides whether to show it. What matters is that the reason
     * exists under an honest name instead of being thrown away.
     */
    char receiver_error[160];


};

#endif
