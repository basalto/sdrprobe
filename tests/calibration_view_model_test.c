#include "check.h"

#include "model/calibration_view_model.h"
#include "runtime/app.h"
#include "runtime/calibration_gate.h"
#include "runtime/installation.h"

#include <string.h>

/*
 * What the Calibration overlay says, decided without a screen.
 *
 * Three decisions, and each was somewhere a second reader could not reach
 * it (`web-visualization/17`): what measured the residuals -- which ADR-0004
 * makes load-bearing and which was a ternary chain inside one `printf`;
 * which clause of the gate is still unsatisfied, which nothing named at all;
 * and what the two references make of each other.
 */

static struct calibration cal;
static double now = 100.0;
static double applied_ppm;
static int gsm_scanning;
static struct calibration_lock staged;

static struct calibration_view_model build(void) {
    struct calibration_view_model out;

    calibration_view_model_build(&cal, now, applied_ppm, gsm_scanning,
                                 &staged, &out);
    return out;
}

/* The button for a correction that names a site and no receiver. */
static void test_the_claim_is_offered_when_it_can_be_taken(void) {
    static struct installation inst;
    struct calibration_view_model m;

    memset(&m, 0, sizeof(m));
    installation_reset(&inst);
    installation_identify(&inst, "SN1", "");
    installation_set_id(inst.site, "home");
    calibration_claim_build(&inst, &m);
    check_str("nothing to claim", m.claim_label, "");

    inst.profile_count = 1;
    installation_set_id(inst.profile[0].site, "home");
    inst.profile[0].ppm = 32;
    calibration_claim_build(&inst, &m);
    check_str("an old one, by its number", m.claim_label, "Claim +32 PPM");

    memset(&m, 0, sizeof(m));
    installation_identify(&inst, "", "");
    calibration_claim_build(&inst, &m);
    check_str("not to a receiver with no name", m.claim_label, "");

    installation_identify(&inst, "SN1", "");
    installation_record_ppm(&inst, 30);
    calibration_claim_build(&inst, &m);
    check_str("nor over a correction of its own", m.claim_label, "");
}

static void blank(void) {
    memset(&cal, 0, sizeof(cal));
    now = 100.0;
    applied_ppm = 0;
    memset(&staged, 0, sizeof(staged));
    cal.started_at = 90.0;      /* ten seconds in: past CALIBRATION_MIN_SECONDS */
}

/* Fill the ring as a real run would, so the gate has something to weigh. */
static void residuals(int count, double sem) {
    cal.track.measurements = count;
    cal.track.recent_count = count;
    cal.track.recent_sem = sem;
    cal.track.recent_center = -31.8;
    cal.track.recent_spread = sem * 3.0;
}

/*
 * What measured them, by name.
 *
 * ADR-0004's rule is that the residual buffer stays source-homogeneous,
 * because a buffer holding two sources passes the gate while suggesting a
 * correction belonging to neither. So the source is not a detail a reader
 * can be left to infer.
 */
static void test_the_source_is_named(void) {
    struct calibration_view_model m;

    blank();
    cal.track.source = CALIBRATION_SOURCE_FCCH;
    m = build();
    check_str("a GSM tone", m.source, "fcch");

    cal.track.source = CALIBRATION_SOURCE_LTE;
    m = build();
    check_str("an LTE cell", m.source, "lte");

    cal.track.source = CALIBRATION_SOURCE_CENTROID;
    m = build();
    check_str("and a carrier's centroid", m.source, "centroid");

    /* A value the enum does not hold reads "unknown" rather than falling
       through to the last branch of a chain, which is what the ternary it
       replaced would have done. */
    cal.track.source = 99;
    m = build();
    check_str("anything else is not the last one", m.source, "unknown");
}

static void test_what_auto_passed_over(void) {
    static struct startup_session search;
    struct calibration_view_model m;

    blank();
    m = build();
    check_int("nothing without a search", m.passed_count, 0);
    calibration_passed_build(&search, &m);
    check_str("and nothing said of it", m.passed_note, "");
    search.passed_count = 1;
    calibration_passed_build(&search, &m);
    check_str("one is one", m.passed_note, "Auto passed over 1 channel:");
    search.passed_count = 20;
    snprintf(search.passed[5], sizeof(search.passed[5]), "ARFCN 17 is not one");
    calibration_passed_build(&search, &m);
    check_int("the count is of all of them", m.passed_count, 20);
    check_str("and it says when some are not listed", m.passed_note,
              "Auto passed over 20 channels, the last of them:");
    check_str("the reason passes through", m.passed[5], "ARFCN 17 is not one");
}

/*
 * Which clause of the gate is unsatisfied.
 *
 * `calibration_is_stable()` returns one bit, so a reader watching a
 * calibration that will not lock could not tell "it needs four more seconds"
 * from "the scatter is too wide to ever settle" -- different situations, and
 * only one is worth waiting out. The clauses are asked in the order the gate
 * ands them, so the name is the reason that will clear first.
 */
static void test_the_gate_says_which_clause_is_unmet(void) {
    struct calibration_view_model m;

    blank();
    cal.track.source = CALIBRATION_SOURCE_FCCH;

    /* One second in, with everything else satisfied. */
    cal.started_at = now - 1.0;
    residuals(CALIBRATION_MIN_RESIDUALS, 0.2);
    m = build();
    check_int("not yet", m.locked, 0);
    check_str("because it has not listened long enough", m.unmet, "too-soon");

    /* Long enough, and not enough of them. */
    cal.started_at = now - 20.0;
    residuals(4, 0.2);
    m = build();
    check_str("too few readings", m.unmet, "too-few-measurements");

    /* Enough of them, scattered too widely to mean anything. */
    residuals(CALIBRATION_MIN_RESIDUALS, CALIBRATION_MAX_SEM_PPM + 0.5);
    m = build();
    check_int("still not locked", m.locked, 0);
    check_str("and this one will not clear by waiting", m.unmet,
              "scatter-too-wide");

    /* And a lock names no clause at all, because there is none. */
    residuals(CALIBRATION_MIN_RESIDUALS, 0.2);
    m = build();
    check_int("locked", m.locked, 1);
    check_str("so nothing is outstanding", m.unmet, "");
}

/*
 * A weak reference is its own clause, and which one depends on the source --
 * an LTE offset needs the cell search to have found a cell, a centroid needs
 * the carrier to stand clear of its floor, and a tone lock is its own
 * quality gate because the detector would not have locked otherwise.
 */
static void test_a_weak_reference_is_named_for_what_it_is(void) {
    struct calibration_view_model m;

    blank();
    cal.started_at = now - 20.0;
    residuals(CALIBRATION_MIN_RESIDUALS, 0.2);

    cal.track.source = CALIBRATION_SOURCE_LTE;
    cal.reference_quality = CALIBRATION_MIN_PSS - 0.1f;
    m = build();
    check_str("a cell the search barely found", m.unmet, "weak-cell");

    cal.track.source = CALIBRATION_SOURCE_CENTROID;
    cal.prominence_db = CALIBRATION_MIN_PROMINENCE_DB - 1.0f;
    m = build();
    check_str("a carrier barely over its floor", m.unmet, "weak-carrier");

    /* The tone, which needs nothing further: the detector locking *is* the
       quality gate. */
    cal.track.source = CALIBRATION_SOURCE_FCCH;
    cal.reference_quality = 0.0f;
    m = build();
    check_int("a tone lock needs no second opinion on quality", m.locked, 1);
    check_str("and names no clause", m.unmet, "");
}

/*
 * Two references measuring one crystal.
 *
 * When they agree the correction is worth trusting; when they do not, that
 * is the most useful thing either has said. One that has measured is
 * **not** a disagreement, and reporting a gap of `0 - 32` as though it were
 * would be the most misleading number on the screen.
 */
static void test_one_reference_is_not_a_disagreement(void) {
    struct calibration_view_model m;

    blank();
    cal.gsm_valid = 1;
    cal.gsm_ppm = -32;
    cal.gsm_arfcn = 113;
    m = build();
    check_int("one reference has measured", m.gsm_valid, 1);
    check_int("the other has not", m.lte_valid, 0);
    check_int("so there is nothing to compare", m.have_both, 0);
    check_close("and no gap is claimed", m.references_apart_ppm, 0.0, 1e-12);
    check_str("nor a verdict", m.references_note, "");

    cal.lte_valid = 1;
    cal.lte_ppm = -33;
    cal.lte_earfcn = 6200;
    m = build();
    check_int("now there are two", m.have_both, 1);
    check_close("a ppm apart, as measured on air",
                m.references_apart_ppm, 1.0, 1e-9);
    check_str("which is agreement", m.references_note,
              "they agree to 1.0 ppm");

    /* And the sign does not matter: what is wanted is how far apart. */
    cal.gsm_ppm = 32;
    m = build();
    check_close("distance, not difference", m.references_apart_ppm, 65.0,
                1e-9);
    check_true("and that is none",
               strstr(m.references_note, "disagree by 65.0 ppm") != NULL);
}

/*
 * Both numbers, because the sequence is what shows whether the scatter is
 * the estimator or the crystal -- which is why `--calibrate` prints every
 * residual rather than a summary.
 */
static void test_this_block_and_the_run_are_both_carried(void) {
    struct calibration_view_model m;

    blank();
    cal.expected_hz = 948400000u;
    cal.offset_hz = -30000.0;
    residuals(40, 0.2);
    m = build();
    check_close("this block's residual", m.observed_ppm,
                -30000.0 / 948400000.0 * 1e6, 1e-9);
    check_close("and the median over the ring", m.centre_ppm, -31.8, 1e-9);
    check_int("with how many are behind it", m.residuals, 40);

    /* No carrier yet is a refusal, not a division. */
    cal.expected_hz = 0;
    m = build();
    check_close("nothing to measure against, no residual", m.observed_ppm,
                0.0, 1e-12);
}

/* The health is where the verdict lives after the overlay closes, and
   nothing here dismisses itself on a timer: a correction is a standing fact
   about the receiver. */
static void test_the_health_travels_by_name(void) {
    struct calibration_view_model m;

    blank();
    m = build();
    check_str("nobody has calibrated this receiver", m.health, "unknown");

    cal.drift_health = CAL_HEALTH_GOOD;
    m = build();
    check_str("backed by a stable lock", m.health, "good");

    cal.drift_health = CAL_HEALTH_DRIFT;
    snprintf(cal.drift_notice, sizeof(cal.drift_notice),
             "Re-check found 4.1 ppm of drift");
    m = build();
    check_str("a re-check found drift", m.health, "drifting");
    check_str("and says what it found", m.drift_notice,
              "Re-check found 4.1 ppm of drift");

    cal.drift_health = CAL_HEALTH_CHECKING;
    m = build();
    check_str("a re-check under way", m.health, "checking");
}

/* Staging moves nothing on this screen, so the screen has to say it. */
static void test_a_staged_lock_says_what_is_left_to_do(void) {
    blank();
    check_str("nothing staged, nothing said", build().staged_note, "");
    staged.valid = 1;
    staged.ppm = 32;
    check_str("staged, and where to go next", build().staged_note,
              "+32 PPM staged, not applied yet: press Apply on the Settings "
              "tab");
}

/* Either scan is a scan to a reader who wants to stop it. */
static void test_either_scan_counts(void) {
    memset(&cal, 0, sizeof(cal));
    check_int("no scan", build().scanning, 0);
    cal.lte_scanning = 1;
    check_int("LTE's", build().scanning, 1);
    cal.lte_scanning = 0;
    gsm_scanning = 1;
    check_int("GSM's", build().scanning, 1);
    gsm_scanning = 0;
}

static void test_what_was_measured_is_shown(void) {
    struct calibration_view_model m;

    blank();
    cal.track.source = CALIBRATION_SOURCE_FCCH;
    cal.started_at = now - 20.0;
    cal.reference_quality = 0.99f;
    residuals(64, 0.2);
    cal.expected_hz = 957600000U;
    cal.measured_hz = 957569000.0;
    cal.offset_hz = -31000.0;
    cal.peak_dbfs = -40.0f;
    cal.floor_dbfs = -80.0f;
    cal.prominence_db = 40.0f;
    m = build();
    check_int("it locks", m.locked, 1);
    check_close("where it read", m.measured_hz, 957569000.0, 0.5);
    check_close("and how far off", m.offset_hz, -31000.0, 0.5);
    check_int("with its level", m.have_level, 1);
    check_close("over the floor", m.prominence_db, 40.0, 1e-3);

    /* The LTE path keeps its correlation in the same field. */
    cal.technology = 1;
    m = build();
    check_int("an LTE cell has no such level", m.have_level, 0);

    cal.technology = 0;
    cal.searching = 1;
    m = build();
    check_int("a search is not a lock", m.locked, 0);
    check_int("and says it is one", m.searching, 1);
}

static void test_a_gps_measures_too(void) {
    struct calibration_view_model m;
    struct receiver_clock clock;

    blank();
    cal.technology = CALIBRATE_ON_GPS;
    cal.track.source = CALIBRATION_SOURCE_GPS;
    cal.started_at = now - 40.0;
    residuals(40, 0.01);
    cal.track.recent_head = 40;
    cal.track.recent_ppm[39] = 3.62;
    m = build();
    check_str("by name", m.source, "gps");
    check_close("the last pulse, with no carrier to measure it by",
                m.observed_ppm, 3.62, 1e-9);
    check_str("no lock without a fix", m.unmet, "no-fix");
    cal.reference_quality = 1.0f;
    m = build();
    check_int("and one with", m.locked, 1);

    cal.gps_valid = 1;
    cal.gps_ppm = -4;
    m = build();
    check_int("alone it agrees with nobody", m.have_both, 0);
    cal.gsm_valid = cal.lte_valid = 1;
    cal.gsm_ppm = -3;
    cal.lte_ppm = -7;
    m = build();
    check_close("of three, the furthest apart", m.references_apart_ppm, 4.0,
                1e-9);
    check_str("as near as Auto asks of its own two", m.references_note,
              "they agree to 4.0 ppm");

    memset(&clock, 0, sizeof(clock));
    calibration_gps_build(&clock, &m);
    check_int("not offered where nothing answers", m.gps_offered, 0);
    clock.known = clock.last.has_pulse = 1;
    calibration_gps_build(&clock, &m);
    check_int("offered where it does", m.gps_offered, 1);
}

int main(void) {
    test_a_gps_measures_too();
    test_what_was_measured_is_shown();
    test_either_scan_counts();
    test_the_source_is_named();
    test_the_claim_is_offered_when_it_can_be_taken();
    test_a_staged_lock_says_what_is_left_to_do();
    test_the_gate_says_which_clause_is_unmet();
    test_a_weak_reference_is_named_for_what_it_is();
    test_one_reference_is_not_a_disagreement();
    test_this_block_and_the_run_are_both_carried();
    test_the_health_travels_by_name();
    test_what_auto_passed_over();
    return check_report("what the Calibration overlay says, decided without "
                        "a screen");
}
