#ifndef CALIBRATION_VIEW_MODEL_H
#define CALIBRATION_VIEW_MODEL_H

#include <stdint.h>

#include "core/hertz.h"

/*
 * What Calibration says, as plain data (`web-visualization/17`).
 *
 * The screen is a staged reference, a residual buffer filling, and a verdict.
 * Three things on it are decisions rather than readings:
 *
 *  - **What measured the residuals**, by name. ADR-0004's whole point is
 *    that a buffer mixing two sources passes the gate while suggesting a
 *    correction belonging to neither, so the source is not a detail -- and
 *    it was spelled in exactly one place, a ternary chain inside
 *    `headless_run.c`'s `cal-measure` line, where the overlay could not
 *    reach it.
 *  - **Which clause of the gate is still unsatisfied.**
 *    `calibration_is_stable()` returns one bit, and a reader watching a
 *    calibration that will not lock cannot tell "it needs four more seconds"
 *    from "the scatter is too wide to ever settle" -- different situations,
 *    and only one is worth waiting out.
 *  - **What the references make of each other.** They measure one crystal:
 *    when they agree the correction is worth trusting, and when they do not,
 *    that is the most useful thing any of them has said.
 *
 * Takes the structs it reads rather than a `const struct app *`, so
 * `check-calibration-view-model` links `-lm` alone.
 */

/*
 * What a correction is worth, and how long it has been standing.
 *
 * Nothing here dismisses itself on a timer: a correction is a standing fact
 * about the receiver, and a surface that erased itself could not answer
 * "what am I corrected by?" a minute later. So the health travels as a name
 * and the notice travels whole.
 */
static inline const char *calibration_health_name(int health) {
    switch (health) {
    case 1:  return "good";      /* CAL_HEALTH_GOOD */
    case 2:  return "drifting";  /* CAL_HEALTH_DRIFT */
    case 3:  return "checking";  /* CAL_HEALTH_CHECKING */
    }
    return "unknown";            /* CAL_HEALTH_UNKNOWN */
}

#define CALIBRATION_VIEW_PASSED_MAX 16

struct calibration_view_model {
    /* Whether the overlay is up, and whether a measurement is under way.
       They are different: the overlay opens on a staged reference and
       nothing is measured until Start. */
    int open;
    int running;

    /* The staged reference. `technology` is 0 for 2G, 1 for 4G and 2
       for the GPS's pulse, which has no channel, and
       `channel` is the ARFCN or EARFCN as typed -- text, because it is text
       until it parses. */
    int technology;
    char channel[16];
    int band;
    int scanning;               /* a calibration-driven band scan is up */
    int searching;              /* Auto: finding a reference and checking it */
    hertz expected_hz;       /* the carrier being measured against */
    /* Where that carrier read, and how far from where it belongs. Zero until
       something was measured. */
    double measured_hz;
    double offset_hz;
    /* The carrier's own level against its guard band, which only a GSM
       measurement takes: an LTE cell is found by correlation. */
    int have_level;
    float peak_dbfs;
    float floor_dbfs;
    float prominence_db;
    char status[160];

    /* What the gate holds. `observed_ppm` is this block's residual and
       `centre_ppm` the median over the ring -- both, because the sequence is
       what shows whether the scatter is the estimator or the crystal, which
       a summary cannot. */
    char source[16];
    double observed_ppm;
    double centre_ppm;
    double sem_ppm;
    double spread_ppm;
    int measurements;
    int residuals;
    double quality;

    /*
     * The verdict, and -- when it is not a lock -- which clause is still
     * unsatisfied, by the name `calibration_gate_unmet()` gives it. Empty
     * once it locks, because then there is no clause to name.
     */
    int locked;
    char unmet[24];

    /* What it would suggest, and what is in force now. */
    double suggested_ppm;
    double applied_ppm;
    /* What has been staged from a lock and is waiting for Apply, or empty.
       Staging changes nothing about the receiver, so without this it looks
       like a button that did nothing. */
    char staged_note[96];
    /* What the button for a correction from before ADR-0018 reads, which names
       a site and no receiver -- or empty when there is none to take, or this
       receiver has one of its own here, or has no name to put on it. */
    char claim_label[32];

    /* The channels Auto passed over and why, a sentence each, newest last. The
       count is of all of them; the sentences are the last few. */
    int passed_count;
    char passed_note[64];       /* the line above them; empty for none */
    char passed[CALIBRATION_VIEW_PASSED_MAX][96];

    /* The references. `have_both` is 0 when fewer than two have measured,
       which is its own answer and not "they disagree"; with three, the two
       furthest apart are compared. */
    int gsm_valid, gsm_arfcn;
    double gsm_ppm;
    int lte_valid, lte_earfcn;
    double lte_ppm;
    int gps_valid;
    double gps_ppm;
    int gps_offered;            /* this receiver has a pulse to measure on */
    int have_both;
    double references_apart_ppm;
    char references_note[96];   /* whether they agree; empty for under two */

    /* The health indicator, which is where the verdict lives after the
       overlay closes. */
    char health[16];
    char drift_notice[160];
};

struct calibration;
struct calibration_lock;

/* Fills `out`. Reads plain fields only -- no I/O. `now` and `applied_ppm` are
   the caller's: the elapsed time the gate measures against, and what the
   receiver is actually corrected by. `staged` is the Settings panel's staged
   lock. */
void calibration_view_model_build(const struct calibration *cal, double now,
                                  double applied_ppm, int gsm_scanning,
                                  const struct calibration_lock *staged,
                                  struct calibration_view_model *out);

struct receiver_clock;

/* Whether the GPS is on offer, filled after the rest. */
void calibration_gps_build(const struct receiver_clock *clock,
                           struct calibration_view_model *out);

struct startup_session;

/* What Auto passed over, filled after the rest. */
void calibration_passed_build(const struct startup_session *search,
                              struct calibration_view_model *out);

struct installation;

/* The claim's part, filled after the rest. */
void calibration_claim_build(const struct installation *inst,
                             struct calibration_view_model *out);

#endif
