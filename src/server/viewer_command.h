#ifndef VIEWER_COMMAND_H
#define VIEWER_COMMAND_H

#include <stddef.h>
#include <stdint.h>

#include "core/hertz.h"

/*
 * The one thing read from a Viewer besides a subscription (ticket 06):
 * a whitespace-delimited command line, parsed with sscanf on the same
 * principle `src/core/capture_sidecar.h` states outright -- this is not a
 * JSON parser and must not become one. `viewer_link.c` decides *that* a
 * line is a command rather than a subscription; parsing what the
 * command actually says lives here, decoupled from sockets and from
 * `struct app`, so it has a check of its own that needs neither.
 */

enum viewer_command_type {
    VIEWER_COMMAND_TUNE = 0,
    VIEWER_COMMAND_VIEW,
    /*
     * `set <field> <value>` stages one Settings field, and `apply` commits the
     * staged set -- so the whole set is validated and applied at once
     * (`web-visualization/17`).
     *
     * They are two commands rather than one because that is load-bearing.
     * One click on a stepper must not restart acquisition, and
     * `apply_settings()` validates the set *together* -- a rejected PPM must
     * not also lose a transform size the reader had just chosen, which is
     * already why that function applies the size first.
     */
    VIEWER_COMMAND_SET,
    VIEWER_COMMAND_APPLY,
    /* `cancel` puts the staged set back to what is applied. */
    VIEWER_COMMAND_CANCEL,
    /*
     * `calibrate gsm|lte|gps` starts a measurement against that reference and
     * `calibrate stop` ends it. Neither applies the result, and that is
     * deliberate: a calibration writes a standing fact about this receiver at
     * this site (ADR-0018, ADR-0022). `calibrate stage` stages a lock's
     * suggestion and `apply` commits it, which is one more deliberate act.
     *
     * Staging is its own word rather than `set ppm <n>` because the number
     * cannot say where it came from: Apply records a measured correction and
     * not a typed one, and a typed one may equal the suggestion
     * (`web-visualization/18`).
     */
    VIEWER_COMMAND_CALIBRATE,
    /*
     * `scan fm` starts the FM band-II walk, `scan lte` the LTE band walk,
     * `scan nr` the 5G one, and `scan stop` ends whichever is running -- the
     * "Scan band" button: the FM Band II table (and its station marks) and
     * the LTE and 5G cell lists stay empty until a scan has run. FM's and
     * LTE's take a live receiver and say so when there is none; 5G's also
     * looks at a recording's one tuning. Unlike
     * `calibrate`, a scan applies nothing and takes no standing decision -- it
     * only fills a list -- so it needs no second deliberate act to be safe.
     */
    VIEWER_COMMAND_SCAN,
    /*
     * `select <kind> <n>` is a click on a view's own list or chart, the way
     * `tune` is a click on FM's Band II table: it chooses what the receiver
     * inspects. `select arfcn <n>` inspects a GSM channel, `select cell <n>`
     * parks on an LTE scan row, `select candidate <n>` inspects a survey
     * candidate . The value is bounded by the runtime function it calls
     * (`gsm_tune_selected`, `scan_select`, `survey_select`), which refuses an
     * out-of-range index rather than this parser.
     */
    VIEWER_COMMAND_SELECT,
    /*
     * `sweep <from> <to> <dwell>` starts a survey sweep over that range, and
     * `sweep stop` ends one. The three fields travel as *text*, not parsed Hz,
     * so the server runs them through the same
     * `parse_frequency`/`parse_seconds` `--survey-range` does ("24M",
     * "948.4M", "0.10") rather than a second parser that could drift. Like
     * `scan`, a sweep applies nothing and takes no standing decision, so it
     * needs no second deliberate act.
     */
    VIEWER_COMMAND_SWEEP,
    /*
     * `survey ask` runs the confirmation pass over what changed, `survey
     * watch` starts a watch and `survey watch stop` ends it -- the "Ask again"
     * and "Watch" buttons. The session refuses with its own words (no
     * receiver, nothing to ask about, no site).
     *
     * `survey zoom <from> <to> <dwell>` sweeps a part of what was swept, and
     * `survey around [dwell]`, `back`, `waterfall` and `inspect` are where the
     * selected candidate goes next (survey_handoff.c).
     */
    VIEWER_COMMAND_SURVEY,
    /*
     * `fft <size>` sets the Scope's transform size for this run only -- the
     * Scope header's stepper, which is deliberately *not* `set fft` + `apply`.
     * The Settings panel persists a resolution to the config because reaching
     * it takes an overlay and an Apply; one step against the chart in front of
     * you, easily an accidental click, must not decide what the program opens
     * with tomorrow. So this changes `app->sv.fft_size` (and the panel's
     * working copy, which follows) and writes nothing. The size rides in
     * `value`; the session refuses one the program does not offer, the same
     * way `set fft` does.
     */
    VIEWER_COMMAND_FFT,
    /*
     * `<view> <action> [value]`: one of a view's own controls, such as
     * `srd up` or `fm tune 89500000`. Which ones there are is a table in
     * viewer_command.c, one row each.
     */
    VIEWER_COMMAND_ACTION
};

enum viewer_action {
    /* FM's own tune rather than `tune`, which moves the receiver and leaves
       the last station's name, bits and audio behind. */
    VIEWER_ACTION_FM_TUNE = 0,
    VIEWER_ACTION_SRD_TUNE,
    VIEWER_ACTION_SRD_DOWN,
    VIEWER_ACTION_SRD_UP,
    VIEWER_ACTION_SRD_HOME,
    VIEWER_ACTION_ADSB_HOME,
    VIEWER_ACTION_GSM_BACK,
    VIEWER_ACTION_LTE_BAND,
    VIEWER_ACTION_LTE_READ_AGAIN,
    /* `lte cell <pci>` shows one cell of the carrier, and `lte any` whichever
       the search names. */
    VIEWER_ACTION_LTE_CELL,
    VIEWER_ACTION_LTE_ANY,
    /* `nr band <n>` is the band Scan walks, and `nr cell <entry>` measures one
       of the cells it listed. */
    VIEWER_ACTION_NR_BAND,
    VIEWER_ACTION_NR_CELL,
    VIEWER_ACTION_NR_AT,
    /* `wifi channel <n>` listens to another, and `wifi save` writes the frame
       log to a file. */
    VIEWER_ACTION_WIFI_CHANNEL,
    VIEWER_ACTION_WIFI_BAND,         /* 2 or 5: `enum wifi_band` */
    VIEWER_ACTION_WIFI_SAVE,
    VIEWER_ACTION_GSM_RECORD,
    VIEWER_ACTION_LTE_RECORD,
    VIEWER_ACTION_ADSB_RECORD,
    VIEWER_ACTION_SRD_RECORD,
    VIEWER_ACTION_SRD_AUTOSAVE,
    /*
     * `signal open <hz> <row>` picks a signal off a waterfall, where `<row>`
     * is the timestamp the row came with: a page may be behind, or have
     * missed rows, so where a row sits on it does not say how old it is.
     */
    VIEWER_ACTION_SIGNAL_OPEN,
    VIEWER_ACTION_SIGNAL_SAVE,
    VIEWER_ACTION_SIGNAL_REPORT,
    VIEWER_ACTION_SIGNAL_CLOSE,
    /* The refinements the synchronisation decode uses, and keeping the last
       good Mode S frame on the charts. */
    VIEWER_ACTION_GSM_FILTER,
    VIEWER_ACTION_GSM_FNCFO,
    VIEWER_ACTION_GSM_TRELLIS,
    VIEWER_ACTION_ADSB_HOLD
};

/* Which survey action a `survey` command names. SITE and ANTENNA carry their
   value in `survey_text`; the rest carry nothing. */
enum viewer_survey_action {
    VIEWER_SURVEY_ASK = 0,
    VIEWER_SURVEY_ASK_STOP,
    VIEWER_SURVEY_WATCH,
    VIEWER_SURVEY_WATCH_STOP,
    VIEWER_SURVEY_SAVE,
    VIEWER_SURVEY_SITE,
    VIEWER_SURVEY_ANTENNA,
    /* Where the selected candidate goes next: a sweep around it, back from
       that sweep, the waterfall, or the decoder its allocation has. They name
       no candidate, because the one selected is the server's to know. */
    VIEWER_SURVEY_AROUND,
    /* The part of the sweep a page has zoomed into, as `sweep` carries a
       range. Its own word because this one can be undone with `back`. */
    VIEWER_SURVEY_ZOOM,
    VIEWER_SURVEY_BACK,
    VIEWER_SURVEY_WATERFALL,
    VIEWER_SURVEY_INSPECT
};

/* What a `select` names: a GSM channel by ARFCN, an LTE scan row by index, or
   a survey candidate by index. */
enum viewer_select {
    VIEWER_SELECT_ARFCN = 0,
    VIEWER_SELECT_CELL,
    VIEWER_SELECT_CANDIDATE
};

/* What a `calibrate` asks for: a measurement on a channel (its number in
   `value`, or 0 for the default), a scan for one (an LTE band in `value`), a
   stop, or the locked suggestion staged. */
enum viewer_calibrate {
    VIEWER_CALIBRATE_GSM = 0,
    VIEWER_CALIBRATE_LTE,
    VIEWER_CALIBRATE_GPS,
    /* Find a reference, measure it, and check it against a second. */
    VIEWER_CALIBRATE_AUTO,
    VIEWER_CALIBRATE_SCAN_GSM,
    VIEWER_CALIBRATE_SCAN_LTE,
    VIEWER_CALIBRATE_STOP,
    VIEWER_CALIBRATE_STAGE,
    /* This site's correction from before ADR-0018, taken as this receiver's. */
    VIEWER_CALIBRATE_CLAIM
};

/* What a `scan` names: a technology's band walk, or a stop.
   `scan stop` ends whichever is running, so a view's Stop button names no
   technology. */
enum viewer_scan {
    VIEWER_SCAN_FM = 0,
    VIEWER_SCAN_LTE,
    VIEWER_SCAN_NR,
    VIEWER_SCAN_GSM,
    VIEWER_SCAN_WIFI,
    VIEWER_SCAN_STOP
};

/* Which Settings field a `set` names. Each is one row in a table the parser
   walks, for the reason the screen names are a table: a hand-written branch
   per name is what left the subscribe parser two names short, silently. */
enum viewer_setting {
    VIEWER_SETTING_PPM = 0,
    VIEWER_SETTING_FFT,
    VIEWER_SETTING_GAIN,
    VIEWER_SETTING_DC,
    VIEWER_SETTING_DRIFT
};

/*
 * The screens `view <name>` can ask for -- `view` names the screen, which is
 * the whole of what a command is for.
 *
 * A screen name is a name for a *destination*, not for a member of `enum
 * active_tab`: a decode view is the Decode tab with that view chosen.
 */
enum viewer_screen {
    VIEWER_SCREEN_SCOPE = 0,
    VIEWER_SCREEN_SURVEY,
    VIEWER_SCREEN_FM,
    VIEWER_SCREEN_GSM,
    VIEWER_SCREEN_ADSB,
    VIEWER_SCREEN_TETRA,
    VIEWER_SCREEN_SRD,
    VIEWER_SCREEN_LTE,
    VIEWER_SCREEN_NR,
    VIEWER_SCREEN_WIFI,
    /* The two overlays. They are screens here for the same reason
       `receiver_state.screen` names them: each is a full-screen modal, so
       "which screen is up" is the overlay, not the tab underneath
       (`web-visualization/17`). */
    VIEWER_SCREEN_SETTINGS,
    VIEWER_SCREEN_CALIBRATION,
    /* And one that stops nothing and needs a receiver with a GPS. */
    VIEWER_SCREEN_GPS
};

struct viewer_command {
    enum viewer_command_type type;
    enum viewer_action action; /* VIEWER_COMMAND_ACTION */
    hertz hz;               /* VIEWER_COMMAND_TUNE, and an action's */
    enum viewer_screen screen; /* VIEWER_COMMAND_VIEW */
    enum viewer_setting setting; /* VIEWER_COMMAND_SET */
    enum viewer_calibrate reference; /* VIEWER_COMMAND_CALIBRATE */
    enum viewer_scan scan;       /* VIEWER_COMMAND_SCAN */
    enum viewer_select select;   /* VIEWER_COMMAND_SELECT */
    /*
     * The value, as a signed integer for every field but the PPM, which has
     * hundredths and its own: a transform size and a gain index are counts, an
     * on/off is 1 or 0, and an action's is whatever its row takes. Both are parsed
     * here rather than passed as text because a command is not a text field --
     * there is no half-typed state to represent, which is the one thing
     * `settings_view_model`'s `staged_ppm` has to carry and this does not.
     * `VIEWER_COMMAND_FFT` also reads its transform size from here.
     */
    int value;
    double ppm;                  /* VIEWER_SETTING_PPM */
    double seconds;              /* VIEWER_ACTION_SRD_RECORD */
    uint64_t row_ms;             /* VIEWER_ACTION_SIGNAL_OPEN */

    /*
     * VIEWER_COMMAND_SWEEP. The range and dwell as the operator typed them,
     * left as text so the server parses them exactly as `--survey-range` is --
     * `parse_frequency` takes "24M"/"948.4M"/plain Hz, `parse_seconds` the
     * dwell. `sweep_stop` is the `sweep stop` form, where the three are
     * unused. Sized like the survey view's own fields (survey_view in app.h).
     */
    char sweep_from[24];
    char sweep_to[24];
    char sweep_dwell[12];
    int sweep_stop;

    enum viewer_survey_action survey_action; /* VIEWER_COMMAND_SURVEY */
    /* `survey around` may carry a dwell in `sweep_dwell`, or leave it empty
       for the one already in the field.
       The site or antenna name for `survey site`/`survey antenna` -- free text
       (a site may contain spaces), sized like the survey view's own fields. */
    char survey_text[64];
};

/* Longest command line this parser will read at all -- past this, a line
   is refused rather than silently truncated. Generous for "tune <hz>"
   and its trailing whitespace; generous for "view survey" too, ticket
   07's own second command, and generous for `set drift off` too. */
#define VIEWER_COMMAND_LINE_MAX 128

/*
 * Parses one line with no trailing newline (the caller has already split
 * on the WebSocket frame boundary, not this). Returns 0 and fills `out` on
 * a recognized, well-formed command -- "tune <hz>" or "view
 * scope|survey|fm". Returns -1 and -- if `error` is non-NULL -- a
 * human-readable reason (truncated to fit `error_cap`, always
 * NUL-terminated) on: an empty or all-whitespace line, a line at or past
 * VIEWER_COMMAND_LINE_MAX, an unrecognized command word, a `tune` value
 * that does not parse as an integer or does not fit `uint32_t`, a `view`
 * naming a screen this build does not have, or a line carrying anything
 * after the value or the screen name but whitespace.
 */
int viewer_command_parse(const char *line, size_t len, struct viewer_command *out,
                         char *error, size_t error_cap);

/* The word `view` takes for a screen. */
const char *viewer_screen_name(enum viewer_screen screen);

/*
 * Whether a command may move the receiver, or change which screen holds it.
 *
 * A drift re-check borrows on top of the screen that is up, so one of these
 * arriving during it either is undone when the check ends or leaves a claim
 * nobody can give back; the session gives the check up first. Not `apply`,
 * `calibrate claim` or a change of site or antenna: they end it themselves,
 * when they are about to move something. Not a recording, which refuses during
 * one and says why.
 */
int viewer_command_moves_receiver(const struct viewer_command *cmd);

#endif
