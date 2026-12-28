#ifndef SURVEY_VIEW_MODEL_H
#define SURVEY_VIEW_MODEL_H

#include "core/reading_origin.h"
#include "model/survey_mark.h"
#include "model/site_seen.h"
#include "core/survey_carrier.h"
#include "model/survey_tuning.h"
#include "core/survey_sweep.h"

/* What this reads, and all of it: the sweep, and the four tuning facts
   `survey_tuning_from()` already gathers. It took a `const struct app *`,
   which made a contract depend on everything the application does
   (`.scratch/layer-boundaries/issues/03-*`). */
struct survey_session;

/*
 * What a survey candidate is, decided once rather than by every drawing that
 * reads one.
 *
 * `draw_survey()`'s per-peak flag word (for the chart's marks) and
 * `draw_peak_list()`'s per-row flags, carrier, shape and history mark were a
 * line-for-line second copy of each other -- both computed
 * `survey_suspect_at(...) | survey_confirmed_flags_at(...)` through the same
 * carrier lookup, and the list went on to look the carrier up a *second* time
 * for its width and shape. ADR-0012: a function that draws may not also
 * decide, and two drawings computing the same decision are one decision with
 * two chances to disagree.
 *
 * `survey_view_model_build()` fills one candidate per swept peak, in the same
 * order as `struct survey_session`'s own `peaks[]` -- so `draw_survey()` reads
 * `candidates[i].flags` where it used to compute `flags[i]`, and
 * `draw_peak_list()` reads a candidate by the same index a visible row names.
 *
 * Reads only plain fields -- no I/O -- so `check-survey-view-model` links
 * `-lm` alone against it, the same as `scope_view_model.h`.
 */
struct survey_candidate_view {
    double hz;             /* the peak's own frequency */
    float power_dbfs;

    /* The carrier this peak belongs to, or none: a step's shoulder can be a
       peak with no carrier grouping ever having found it worth one. */
    int has_carrier;
    double carrier_centre_hz;  /* valid only when has_carrier */
    double width_hz;           /* valid only when has_carrier */
    enum survey_shape shape;   /* valid only when has_carrier */

    /* The sweep's own suspicion, OR'd with whatever a confirmation pass
       settled at the carrier's centre (or the peak's own frequency, absent a
       carrier) -- survey_suspect_warns/_empty/_contested() read this. */
    unsigned flags;

    /* What this site has heard of it before, SITE_SEEN_UNKNOWN with no
       history loaded. */
    enum site_seen seen;

    /*
     * Which of the four marks this candidate wears, decided here from the
     * flags above rather than by each reader. The chart and the wire both
     * take it: two readers deriving a mark from one flag word is two
     * chances to disagree, and the browser did disagree for months
     * (`web-visualization/15`).
     */
    enum survey_peak_mark mark;
};

/*
 * Everything ticket 07's own comment names as still missing, on
 * `survey_candidate_view`'s day: `ss->power`, `bins`, the sweep's step and
 * status. **Not the drag/zoom window** -- that is an input-mapping concern
 * (the chart's own frequency-to-pixel arithmetic under a narrowed view), and
 * it belongs to the browser drawing it.
 *
 * `power` is capped at `SURVEY_VIEW_MODEL_MAX_BINS` -- `SURVEY_BINS` itself,
 * so nothing is ever truncated; the cap exists so a reader sizing a buffer
 * from this header needs no other one.
 */
#define SURVEY_VIEW_MODEL_MAX_BINS SURVEY_BINS

/*
 * The Selected-candidate detail panel, as a list of ready-to-draw lines rather
 * than a struct of fields each reader re-decides how to lay out.
 *
 * `draw_detail()` was ~150 lines of decisions -- which sentences, in what
 * order, at what emphasis -- and a browser reproducing them field by field
 * would be the eleventh place this repository's two readers quietly came apart
 * (the web-view skill lists the other ten). So the decision is the *list*: the
 * builder decides every line and its tone once, and the browser renders it
 * without choosing what to show. The same goes for the button that opens a
 * decoder: whether there is one, and what it says, is `inspect_label`.
 */
enum survey_detail_tone {
    SURVEY_DETAIL_BRIGHT = 0,  /* the headline: the selected frequency */
    SURVEY_DETAIL_VALUE,       /* a measured number */
    SURVEY_DETAIL_MUTED,       /* a qualifier under a claim */
    SURVEY_DETAIL_ACTIVE,      /* measuring, or "nothing measurable" */
    SURVEY_DETAIL_INFO,        /* the band-plan allocation */
    SURVEY_DETAIL_WARN         /* a suspicion the measurement raises */
};

#define SURVEY_DETAIL_MAX_LINES 24
#define SURVEY_DETAIL_TEXT 128

struct survey_detail_line {
    char text[SURVEY_DETAIL_TEXT];
    int indent;                 /* 0 a claim, 1 a qualifier beneath it */
    enum survey_detail_tone tone;
};

struct survey_detail_view {
    /* 0 means nothing is selected -- the panel shows "click a candidate" and no
       lines. Otherwise `line[0..count)` are the detail, already decided. */
    int selected;
    int index;                  /* which candidate, or -1 */
    int line_count;
    struct survey_detail_line line[SURVEY_DETAIL_MAX_LINES];
    /* What the button that opens this in its decoder reads, or empty when
       there is no such button: nothing here decodes the allocation, or the
       candidate has not been measured and so has no centre to point at. */
    char inspect_label[40];
};

/* The tone's name, keyed on the wire and in the browser by name and never by
   this enum's integer (the web-view skill's rule: an ordinal re-declared wrong
   is how the survey marks shipped swapped for months). Inline, so the wire
   writer needs only this header and not the builder's translation unit. */
static inline const char *survey_detail_tone_name(enum survey_detail_tone tone) {
    switch (tone) {
    case SURVEY_DETAIL_BRIGHT: return "bright";
    case SURVEY_DETAIL_VALUE:  return "value";
    case SURVEY_DETAIL_MUTED:  return "muted";
    case SURVEY_DETAIL_ACTIVE: return "active";
    case SURVEY_DETAIL_INFO:   return "info";
    case SURVEY_DETAIL_WARN:   return "warn";
    }
    return "value";
}

/*
 * One allocation the band picker offers, which the browser fills its range
 * fields from. Reachability is the tuner's, so the list is the receiver's and
 * not a constant (survey_bands.h): an R820T and a B210 get different lists.
 * Constant for a session, but small, so it rides survey_state rather than
 * earning a stream of its own.
 */
#define SURVEY_VIEW_MODEL_MAX_BANDS 96

/* At least CONFIG_SITES_MAX and CONFIG_ANTENNAS_MAX, which a model may not
   see. The builder asserts it. */
#define SURVEY_VIEW_MODEL_PLACES 16
/* As many as the session keeps, which the builder asserts too. */
#define SURVEY_VIEW_MODEL_MISSING 32
struct survey_band_view {
    char name[48];
    double from_hz;     /* the range a sweep of it should cover, clipped to */
    double to_hz;       /* the tuner's reach, with a little air each side */
    double dwell_s;     /* the dwell that suits its width */
};

/* An allocation the swept range touches, whole and not clipped to it. `name`
   points into the band plan, which is constant. */
struct survey_allocation_view {
    const char *name;
    double lower_hz, upper_hz;
};

struct survey_view_model {
    struct survey_candidate_view candidates[SURVEY_MAX_PEAKS];
    int candidate_count;

    /* The allocations this receiver can reach, for the Band picker. */
    struct survey_band_view bands[SURVEY_VIEW_MODEL_MAX_BANDS];
    int band_count;

    /* What the swept range is set aside for. Not the list above: that is what
       this receiver can reach, which for a capture is nothing. */
    struct survey_allocation_view allocations[SURVEY_VIEW_MODEL_MAX_BANDS];
    int allocation_count;

    /* Whether a sweep is currently walking the range below, and what the
       status line says -- "sweeping...", "nothing found", a count of
       candidates, a refusal. One string rather than the several booleans a
       reader would otherwise have to recombine into one sentence. */
    int sweeping;
    /* Whether a watch is folding each sweep into the site's history and going
       round again -- so the browser's Watch button can read "Stop", the way the
       window's does. */
    int watching;
    /* Whether a narrowing sweep set an earlier one aside that can be gone
       back to now -- not while the receiver is walking or asking again. */
    int can_go_back;
    /* Where a sweep, or the pass that asks again, has got to: counted from
       one, and zero when it is not running. */
    int step, step_count;
    int asking, ask_count;
    /* How many of the marks are changes worth asking about, and how many
       sweeps a watch has folded in. */
    int change_count;
    int watch_sweeps;
    /* What this site has heard before inside the range and this sweep did
       not. */
    int missing_count;
    struct survey_missing_view {
        double hz;
        char heard[96];
    } missing[SURVEY_VIEW_MODEL_MISSING];
    char status[200];

    /* The range actually swept, and its own spectrum -- power against
       frequency, the chart's whole data. Zero bins and zero-valued bounds
       before anything has ever swept, which is a fact rather than a
       placeholder: nothing has been measured yet. */
    double lower_hz;
    double upper_hz;
    int bins;
    float power[SURVEY_VIEW_MODEL_MAX_BINS];

    /* Where the receiver is and what it is listening with, and every site and
       antenna named before, most recent first. Pointers into the
       configuration, good until it next changes. Empty until
       `survey_places_build()`. */
    const char *site;
    const char *antenna;
    int site_count;
    const char *sites[SURVEY_VIEW_MODEL_PLACES];
    /* The correction this receiver would be given there, "+32 ppm" -- or
       empty, for a place it was never calibrated at. */
    char site_ppm[SURVEY_VIEW_MODEL_PLACES][24];
    int antenna_count;
    const char *antennas[SURVEY_VIEW_MODEL_PLACES];
};

/*
 * Fills `out` from the current sweep in `app->survey.session`. `out` is not a
 * snapshot to keep past this frame: a candidate's carrier and history mark
 * are read fresh every call, the same as the drawing they replace did.
 */
void survey_view_model_build(const struct survey_session *ss,
                             const struct survey_record_tuning *tuning,
                             struct survey_view_model *out);

/*
 * The detail for the candidate `draw_detail()` would show -- `selected` is the
 * survey view's selected index (negative for none), `selected_hz` the
 * frequency that index sits at (`survey_bin_hz`), used only when no
 * measurement has refined it. Reads the session's measurement and the shared
 * decision functions (`signal_findings_from`, `survey_suspect_*`, the band
 * plan), so there is one decided list.
 */
void survey_detail_view_build(const struct survey_session *ss,
                              const struct survey_record_tuning *tuning,
                              int selected, double selected_hz,
                              struct survey_detail_view *out);

struct config;
struct installation;

/* The installation part of the model, filled after the rest. */
void survey_places_build(const struct config *config,
                         const struct installation *inst,
                         struct survey_view_model *out);

#endif
