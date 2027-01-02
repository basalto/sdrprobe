#include "check.h"

#include "model/lte_view_model.h"
#include "runtime/app.h"

#include <string.h>

/*
 * What the LTE screen says, decided without a screen.
 *
 * The three things worth a check are the three the screen decides rather
 * than reads: the crystal error, which is a property of the *receiver* and
 * not of this carrier; the statistics table, whose reset on a change of
 * identity is load-bearing because a carrier here alternates between two
 * cells block to block; and the findings, which are prose one decider
 * chose.
 */

static struct lte_view lte;
static struct lte_view_context ctx;

static struct lte_view_model build(uint32_t hz) {
    struct lte_view_model out;

    ctx.centre_hz = hz;
    lte_view_model_build(&lte, &ctx, &out);
    return out;
}

static void blank(void) {
    memset(&lte, 0, sizeof(lte));
    memset(&ctx, 0, sizeof(ctx));
    ctx.on_grid = 1;
    ctx.receiver_mode = 1;
}

/*
 * The identity, and nothing under it unless there is one.
 *
 * A cell's fields left standing after the search stopped finding it would
 * put last block's PCI under this block's heading -- wrong in the one way
 * a reader would never question.
 */
static void test_no_cell_carries_no_cell(void) {
    struct lte_view_model m;

    blank();
    lte.session.cell.pci = 28;
    lte.session.cell.n_id_1 = 9;
    lte.session.cell.n_id_2 = 1;

    m = build(796000000u);
    check_int("no cell this block", m.cell_valid, 0);
    check_int("so no identity under it", m.pci, 0);
    check_int("nor its group", m.n_id_1, 0);

    lte.session.cell_valid = 1;
    m = build(796000000u);
    check_int("found", m.cell_valid, 1);
    check_int("PCI", m.pci, 28);
    check_int("N_ID_1", m.n_id_1, 9);
    check_int("N_ID_2", m.n_id_2, 1);
}

/*
 * The crystal error in parts per million, which is the figure that
 * transfers: it is a property of the receiver's crystal rather than of this
 * carrier, so it compares with what a GSM calibration measured on a
 * different band. The hertz stay in the statistics table.
 */
static void test_the_crystal_error_is_the_receivers(void) {
    struct lte_view_model m;

    blank();
    lte.session.cell_valid = 1;
    lte.session.cell.frequency_offset_hz = -28100.0;

    m = build(796000000u);
    check_close("-28.1 kHz at 796 MHz is -35.3 ppm", m.crystal_ppm,
                -28100.0 * 1e6 / 796000000.0, 1e-6);

    /* The same *offset* at a different tuning is a different ppm -- which
       is the whole reason the ppm is the figure carried up with the facts
       and the hertz are left down in the readings. */
    m = build(1800000000u);
    check_true("and the same offset higher up is a smaller error",
               m.crystal_ppm > -35.3 + 1e-9);

    /* A tuning of zero is a refusal, not a division. */
    m = build(0u);
    check_close("no tuning, no ppm", m.crystal_ppm, 0.0, 1e-12);
}

/*
 * The statistics are a table of what each measurement *did*, and they are
 * carried only while they belong to somebody. `valid` says whether the
 * `pci` beside them means anything yet.
 */
static void test_statistics_travel_only_when_they_belong_to_a_cell(void) {
    struct lte_view_model m;

    blank();
    lte.session.stats.pci = 28;
    lte.session.stats.rsrp_dbfs.min = -40.6f;
    lte.session.stats.rsrp_dbfs.max = -39.3f;
    lte.session.stats.rsrp_dbfs.sum = -80.0;
    lte.session.stats.rsrp_dbfs.count = 2;

    m = build(796000000u);
    check_int("nobody owns them yet", m.stats_valid, 0);
    check_int("so they are not carried", (long)m.stats.rsrp_dbfs.count, 0);

    lte.session.stats.valid = 1;
    m = build(796000000u);
    check_int("now they belong to a cell", m.stats_valid, 1);
    check_int("whose", m.stats.pci, 28);
    check_close("smallest", m.stats.rsrp_dbfs.min, -40.6, 1e-5);
    check_close("largest", m.stats.rsrp_dbfs.max, -39.3, 1e-5);
    check_close("and the mean is the sum over the count",
                lte_stat_mean(&m.stats.rsrp_dbfs), -40.0, 1e-9);
}

/*
 * The broadcast, and its bandwidth in megahertz -- which is what is
 * *transmitted* rather than what is allocated: a 50-block cell occupies
 * 9 MHz of a 10 MHz channel.
 */
static void test_the_broadcast_reports_what_is_transmitted(void) {
    struct lte_view_model m;

    blank();
    lte.session.mib.bandwidth_prb = 50;
    lte.session.mib.phich_resource_sixths = 1;
    lte.session.mib.antenna_ports = 2;
    lte.session.mib.system_frame_number = 618;
    lte.session.mib.quarter = 2;

    m = build(796000000u);
    check_int("no broadcast read yet", m.mib_valid, 0);
    check_int("so no bandwidth", m.bandwidth_rb, 0);

    lte.session.mib_valid = 1;
    lte.session.mib_pci = lte.session.cell.pci;
    m = build(796000000u);
    check_int("read", m.mib_valid, 1);
    lte.session.mib_pci++;
    m = build(796000000u);
    check_int("but not under another cell", m.mib_valid, 0);
    lte.session.mib_pci--;
    m = build(796000000u);
    check_int("fifty resource blocks", m.bandwidth_rb, 50);
    check_str("and the PHICH is one sentence, worded once", m.phich,
              "normal, 1/6");
    check_close("which is 9 MHz transmitted, not the 10 allocated",
                m.bandwidth_mhz, 9.0, 1e-9);
    check_int("two antenna ports", m.antenna_ports, 2);
    check_int("frame number", m.frame_number, 618);
    check_int("and which quarter of the 40 ms period", m.quarter, 2);
}

/* The findings are chosen by one decider, so the window and a browser
   cannot word the same numbers differently. With no statistics there is
   nothing to say, and saying nothing is the honest answer. */
static void test_findings_come_already_worded(void) {
    struct lte_view_model m;

    blank();
    m = build(796000000u);
    check_int("nothing measured, nothing claimed", m.findings.count, 0);

    lte.session.stats.valid = 1;
    lte.session.stats.pci = 28;
    /* The primary sequence's correlation is what says anything was heard at
       all, and `lte_findings_from()` refuses without it. */
    lte.session.stats.pss.sum = 0.82;
    lte.session.stats.pss.count = 1;
    lte.session.stats.sinr_db.min = 25.0f;
    lte.session.stats.sinr_db.max = 25.0f;
    lte.session.stats.sinr_db.sum = 25.0;
    lte.session.stats.sinr_db.count = 1;
    lte.session.stats.rsrq_db.sum = -14.0;
    lte.session.stats.rsrq_db.count = 1;
    m = build(796000000u);
    check_true("with measurements there is something to say",
               m.findings.count > 0);
    check_true("and it is a sentence, not a code",
               strlen(m.findings.line[0]) > 8);
}

/* The band scan's rows travel, clamped -- a scan needs a live receiver, and
   a live receiver is exactly who watches from elsewhere. */
static void test_the_scan_rows_travel_clamped(void) {
    struct lte_view_model m;

    blank();
    lte.scan.found[0].pci = 28;
    lte.scan.found[0].earfcn = 6200;
    lte.scan.found_count = 1;
    m = build(796000000u);
    check_int("one row", m.found_count, 1);
    check_int("its identity", m.found[0].pci, 28);
    check_int("and its channel", (long)m.found[0].earfcn, 6200);

    check_str("with rows there is no note to make", m.scan_note, "");

    lte.scan.found_count = LTE_SCAN_MAX_FOUND * 2;
    m = build(796000000u);
    check_int("an impossible count is clamped", m.found_count,
              LTE_VIEW_MODEL_FOUND);
    lte.scan.found_count = -3;
    m = build(796000000u);
    check_int("and a negative one carries nothing", m.found_count, 0);
}

/* Whose each cell is, or why that is not known. */
static void test_a_row_says_whose_it_is(void) {
    static const struct { enum lte_whose whose; const char *said; } why[] = {
        { LTE_WHOSE_NO_BROADCAST, "its broadcast did not read" },
        { LTE_WHOSE_UNREAD, "SIB1 did not read" },
        { LTE_WHOSE_OUT_OF_REACH, "the receiver samples too slowly" },
        { LTE_WHOSE_REFUSED, "the receiver would not move" },
    };
    struct lte_found_cell *cell = &lte.scan.found[0];
    struct lte_view_model m;
    size_t i;

    blank();
    lte.scan.found_count = 2;
    m = build(796000000u);
    check_str("a scan that asks nobody", m.found[0].operators, "--");
    lte.scan.purpose = LTE_SCAN_FOR_OPERATORS;
    m = build(796000000u);
    check_str("one that was stopped", m.found[0].operators, "not asked");
    lte.scan.phase = LTE_SCAN_WHOSE;
    lte.scan.entry = 1;
    m = build(796000000u);
    check_str("one under way", m.found[0].operators, "still to be asked");
    check_str("and how far it is", m.scan_progress,
              "asking whose each cell is: 2 of 2");
    for (i = 0; i < sizeof(why) / sizeof(why[0]); i++) {
        cell->whose = why[i].whose;
        m = build(796000000u);
        check_str("why not", m.found[0].operators, why[i].said);
        check_true("and nothing beside it", !m.found[0].operators_read &&
                   !strcmp(m.found[0].tracking_area, "--") &&
                   !strcmp(m.found[0].cell_identity, "--"));
    }

    cell->whose = LTE_WHOSE_READ;
    cell->sib1.plmn_count = 2;
    strcpy(cell->sib1.plmn[0].mcc, "001");
    strcpy(cell->sib1.plmn[0].mnc, "01");
    strcpy(cell->sib1.plmn[1].mcc, "001");
    strcpy(cell->sib1.plmn[1].mnc, "02");
    cell->sib1.plmn[1].reserved = 1;
    cell->sib1.tracking_area = 7;
    cell->sib1.cell_identity = 268435455u;
    m = build(796000000u);
    check_true("read", m.found[0].operators_read);
    check_str("the operators", m.found[0].operators,
              "001-01, 001-02 (reserved)");
    check_str("the tracking area", m.found[0].tracking_area, "7");
    check_str("the cell identity", m.found[0].cell_identity, "268435455");
}

/*
 * Four things produce an empty scan table and they are not the same answer.
 * A reader seeing no rows and no sentence cannot tell "nobody pressed Scan"
 * from "everything found was withdrawn on its second look", and it is the
 * second that is a finding about the band.
 */
static void test_an_empty_table_says_why(void) {
    struct lte_view_model m;

    blank();
    m = build(796000000u);
    check_str("idle, with a receiver", m.scan_note, "Press Scan band.");

    ctx.receiver_mode = 0;
    m = build(796000000u);
    check_str("a capture holds one tuning", m.scan_note,
              "A scan needs a live receiver; a capture holds one tuning.");

    ctx.receiver_mode = 1;
    lte.scan.confirm_dropped = 3;
    m = build(796000000u);
    check_str("looked at, and everything withdrawn", m.scan_note,
              "Nothing held up: every candidate failed its second look.");

    lte.scan.phase = LTE_SCAN_SWEEP;
    m = build(796000000u);
    check_str("still going", m.scan_note, "Looking...");
    check_true("and the progress line is empty without a band",
               m.scan_progress[0] == '\0');

    /* The confirmation pass counts its own entries, because the sweep's line
       would sit at 100% and read as a scan that had hung. */
    lte.scan.phase = LTE_SCAN_CONFIRM;
    lte.scan.entry = 2;
    lte.scan.confirm_total = 9;
    m = build(796000000u);
    check_str("the pass says where it is", m.scan_progress,
              "confirming 6 of 9   3 dropped");

    /* Ended by the receiver, which is neither of those, and is said beside
       whatever had been found. */
    lte.scan.phase = LTE_SCAN_IDLE;
    strcpy(lte.scan.problem, "The receiver would not tune to 796.0 MHz: no");
    m = build(796000000u);
    check_str("why it ended", m.scan_note, lte.scan.problem);
    lte.scan.found_count = 1;
    m = build(796000000u);
    check_str("with cells in the list too", m.scan_note, lte.scan.problem);
}

/*
 * The band the *tuning* is in, and the band the picker is showing.
 *
 * Two different facts, and the header printed the second under a caption
 * promising the first for long enough to be worth a comment in the view:
 * `--earfcn 3475` tunes 927.5 MHz in band 8 and it read "band 20", because
 * the buttons default to band 20 and the frequency beside it was right, so
 * nothing on screen contradicted it.
 */
static void test_the_tuned_band_is_not_the_picked_band(void) {
    struct lte_view_model m;

    blank();
    ctx.band_number = 20;       /* whichever button is lit */
    ctx.tuned_band = 8;         /* where the receiver actually is */
    ctx.tuned_band_name = "900 MHz";
    lte.earfcn = 3475;

    m = build(927500000u);
    check_int("the picker's band", m.band, 20);
    check_int("and the tuning's, which is a different fact", m.tuned_band, 8);
    check_str("spoken of as the band plan spells it", m.tuned_band_name,
              "900 MHz");

    /* A tuning in no band at all is named rather than left blank, because a
       header reading "band 0 ()" is worse than one saying it does not
       know. */
    ctx.tuned_band = 0;
    ctx.tuned_band_name = NULL;
    m = build(927500000u);
    check_str("and a tuning in no band says so", m.tuned_band_name,
              "unknown");
}

/*
 * A cell is being found and none of its broadcasts is confirmed.
 *
 * The one reading of the funnel a reader acts on, and the state two empty
 * panels cannot express. It reads `cells_found` rather than `blocks_seen`
 * because a block is only an opportunity: the fault worth colouring is a
 * cell that is there and will not give up a message.
 */
static void test_a_cell_that_will_not_speak_is_its_own_answer(void) {
    struct lte_view_model m;

    blank();
    lte.session.blocks_seen = 400;
    m = build(796000000u);
    check_int("blocks with nothing in them are not a fault", m.funnel_warn, 0);

    lte.session.cells_found = 300;
    m = build(796000000u);
    check_int("a cell that never confirms is", m.funnel_warn, 1);

    lte.session.mibs_confirmed = 1;
    m = build(796000000u);
    check_int("and one confirmation clears it", m.funnel_warn, 0);
}

/* A marker is a claim that something is there. There is one exactly when
   there is a cell, and it names it. */
static void test_the_marker_claims_only_what_was_found(void) {
    struct lte_view_model m;

    blank();
    lte.session.cell.pci = 28;
    m = build(796000000u);
    check_str("no cell, no claim", m.marker_label, "");

    lte.session.cell_valid = 1;
    m = build(796000000u);
    check_str("and with one, its identity", m.marker_label, "PCI 28");
}

/*
 * What pressing Scan would cost. Three hundred tunings is not a thing to
 * start without being told, and the sentence goes quiet during a scan
 * because the progress line is saying where it is.
 */
static void test_the_scan_says_what_it_would_cost(void) {
    struct lte_view_model m;

    blank();
    m = build(796000000u);
    check_str("no band picked, nothing to cost", m.scan_cost, "");

    ctx.band_number = 20;
    ctx.scan_channels = 300;
    ctx.scan_first_pass_seconds = 40.0;
    ctx.scan_all_seconds = 170.0;
    m = build(796000000u);
    check_str("and with one, what it would take", m.scan_cost,
              "300 channels; about 40 s for the first pass, 170 s for all "
              "of them");

    lte.scan.phase = LTE_SCAN_SWEEP;
    m = build(796000000u);
    check_str("silent while one is running", m.scan_cost, "");
}

/* The analysis charts behind "Show charts": the cell-search trace (PSS, SSS,
   channel, PBCH elements) and the port coherence, carried for the browser. */
static void test_the_analysis_charts_are_carried(void) {
    struct lte_view_model m;
    int i;

    blank();
    lte.trace.valid = 1;
    lte.trace.profile_count = 193;
    lte.trace.candidate_count = 168;
    lte.trace.candidate_best = 42;
    lte.trace.channel_count = 72;
    lte.trace.element_count = 240;
    for (i = 0; i < 193; i++) lte.trace.profile[i] = (float)i;
    for (i = 0; i < 72; i++) lte.trace.channel_db[i] = -3.0f;
    for (i = 0; i < 240; i++) {
        lte.trace.element_i[i] = 1.0f;
        lte.trace.element_q[i] = -1.0f;
    }
    lte.session.measured.ports_valid = 1;
    for (i = 0; i < LTE_PORT_COUNT; i++) lte.session.measured.coherence[i] = 0.5f;

    m = build(796000000u);

    check_int("the trace is carried", m.trace_valid, 1);
    check_int("the PSS profile length", m.profile_count, 193);
    check_int("the SSS candidate count", m.candidate_count, 168);
    check_int("the winning N_ID_1 travels", m.candidate_best, 42);
    check_int("the channel subcarrier count", m.channel_count, 72);
    check_close("the channel values are carried", m.channel_db[0], -3.0, 1e-6);
    check_int("the PBCH element count", m.element_count, 240);
    check_close("the constellation x is carried", m.element_i[0], 1.0, 1e-6);
    check_int("the port coherence is carried", m.port_coherence_valid, 1);
    check_int("one value per port", m.port_count, LTE_PORT_COUNT);
    check_close("the coherence values are carried", m.port_coherence[0], 0.5,
                1e-6);
}

/*
 * An operator stands under one identity on one carrier, and is gone the
 * moment either is another's.
 */
static void test_an_operator_belongs_to_its_cell(void) {
    struct lte_view_model m;
    struct lte_mib mib;
    struct lte_sib1_message *said;

    blank();
    lte.session.cell_valid = 1;
    lte.session.cell.pci = 28;
    memset(&mib, 0, sizeof(mib));
    mib.bandwidth_prb = 50;
    lte_sib1_session_observe(&lte.sib1, 796000000u, &lte.session.cell, &mib);
    m = build(796000000u);
    check_int("nothing read", m.sib1_valid, 0);
    check_str("and says so", m.sib1_note, "SIB1 has not been read yet.");
    check_int("nothing to read again", m.sib1_can_read_again, 0);

    lte_sib1_session_borrowed(&lte.sib1, 0.0);
    m = build(796000000u);
    check_int("reading", m.sib1_reading, 1);
    check_str("in words", m.sib1_note, "Reading SIB1 at 15.36 MS/s; the "
              "measurements are paused.");
    lte_sib1_session_returned(&lte.sib1);

    lte.sib1.cells[0].outcome = LTE_SIB1_OUT_OF_REACH;
    m = build(796000000u);
    check_int("asking a narrow source twice is no use",
              m.sib1_can_read_again, 0);
    lte.sib1.cells[0].outcome = LTE_SIB1_TIMED_OUT;
    m = build(796000000u);
    check_int("a time limit is worth another go", m.sib1_can_read_again, 1);
    check_int("and is no answer", m.sib1_valid, 0);

    lte.sib1.cells[0].outcome = LTE_SIB1_ANSWERED;
    said = &lte.sib1.cells[0].message;
    said->plmn_count = 2;
    strcpy(said->plmn[0].mcc, "001");
    strcpy(said->plmn[0].mnc, "01");
    strcpy(said->plmn[1].mcc, "999");
    strcpy(said->plmn[1].mnc, "001");
    said->plmn[1].reserved = 1;
    said->tracking_area = 0x1234;
    said->cell_identity = 0xffffffe;
    said->barred = 1;
    said->band = 20;
    m = build(796000000u);
    check_int("read", m.sib1_valid, 1);
    check_str("every operator, zeros kept", m.operators,
              "001 / 01, 999 / 001 (reserved)");
    check_int("tracking area", m.tracking_area, 0x1234);
    check_int("cell identity", (long)m.lte_cell_identity, 0xffffffe);
    check_int("barred", m.barred, 1);
    check_int("the band it names", m.sib1_band, 20);
    check_str("nothing to explain", m.sib1_note, "");
    check_int("it can be asked again", m.sib1_can_read_again, 1);

    m = build(801000000u);
    check_int("another carrier", m.sib1_valid, 0);
    check_str("has no operator", m.operators, "");
    lte.session.cell.pci = 29;
    m = build(796000000u);
    check_int("nor has another identity", m.sib1_valid, 0);
    lte.session.cell.pci = 28;
    lte.session.cell_valid = 0;
    m = build(796000000u);
    check_int("nor has no cell", m.sib1_valid, 0);

    /* The longest list there is still ends inside its field. */
    lte.session.cell_valid = 1;
    said->plmn_count = LTE_PLMN_MAX;
    for (int i = 0; i < LTE_PLMN_MAX; i++) {
        strcpy(said->plmn[i].mcc, "999");
        strcpy(said->plmn[i].mnc, "999");
        said->plmn[i].reserved = 1;
    }
    m = build(796000000u);
    check_size("six reserved networks", strlen(m.operators),
               6 * strlen("999 / 999 (reserved)") + 5 * 2);
}

static void test_the_cells_of_the_carrier(void) {
    struct lte_view_model m;
    struct lte_mib mib;

    blank();
    m = build(796000000u);
    check_int("none", m.here_count, 0);
    lte.session.cell_valid = 1;
    lte.session.cell.pci = 158;
    lte.session.carrier_hz = 796000000u;
    lte.session.carrier_count = 2;
    lte.session.carrier[0].pci = 59;
    lte.session.carrier[1].pci = 158;
    m = build(796000000u);
    check_int("two", m.here_count, 2);
    check_int("one is not shown", m.here[0].shown, 0);
    check_int("the other is", m.here[1].shown, 1);
    check_int("which nobody picked", m.here[1].picked, 0);
    check_str("nor has it said whose it is", m.here[1].operators, "");
    check_str("and nothing was taken out", m.cell_under, "");

    lte.session.have_picked = 1;
    lte.session.picked_pci = 158;
    lte.session.have_over = 1;
    lte.session.over_pci = 59;
    memset(&mib, 0, sizeof(mib));
    mib.bandwidth_prb = 50;
    lte_sib1_session_observe(&lte.sib1, 796000000u, &lte.session.cell, &mib);
    lte.sib1.cells[0].outcome = LTE_SIB1_ANSWERED;
    lte.sib1.cells[0].message.plmn_count = 1;
    strcpy(lte.sib1.cells[0].message.plmn[0].mcc, "001");
    strcpy(lte.sib1.cells[0].message.plmn[0].mnc, "01");
    m = build(796000000u);
    check_int("picked", m.here[1].picked, 1);
    check_int("and only that one", m.here[0].picked, 0);
    check_str("whose it is", m.here[1].operators, "001-01");
    check_str("what it was under", m.cell_under,
              "Measured with cell 59 taken out.");
    m = build(801000000u);
    check_int("a list is about one carrier", m.here_count, 0);
    lte.scan.phase = LTE_SCAN_SWEEP;
    m = build(796000000u);
    check_int("and a scan is on none", m.here_count, 0);
}

/* 5G as the cell tells it, with the frequencies the 5G tab can be sent to. */
static void test_what_it_says_of_5g(void) {
    static const int reaches[] = { 28, 78 };
    struct lte_view_model m;
    struct lte_mib mib;
    struct lte_sib1_cell *cell = &lte.sib1.cells[0];

    blank();
    memcpy(ctx.nr_bands, reaches, sizeof(reaches));
    ctx.nr_band_count = 2;
    lte.session.cell_valid = 1;
    lte.session.cell.pci = 28;
    memset(&mib, 0, sizeof(mib));
    mib.bandwidth_prb = 50;
    lte_sib1_session_observe(&lte.sib1, 796000000u, &lte.session.cell, &mib);
    m = build(796000000u);
    check_str("not before SIB1", m.nr.offer, "--");
    check_int("nor its blocks", m.blocks.count, 0);
    check_str("and where they are listed", m.blocks.note,
              "The list is in SIB1, which has not been read.");

    cell->outcome = LTE_SIB1_ANSWERED;
    cell->message.plmn_count = 1;
    strcpy(cell->message.plmn[0].mcc, "001");
    strcpy(cell->message.plmn[0].mnc, "01");
    cell->message.schedule.read = 1;
    cell->message.schedule.window = 10;
    si_schedule_add(&cell->message.schedule, 2, 0, 1, 80, 0);
    si_schedule_add(&cell->message.schedule, 24, 0, 2, 640, 0);
    cell->nr.offer_state = cell->nr.list_state = LTE_SI_READING;
    m = build(796000000u);
    check_int("the operators do not wait for it", m.sib1_valid, 1);
    check_str("under way", m.nr.offer, "being read");
    check_int("so not to be asked again yet", m.sib1_can_read_again, 0);
    check_int("three blocks", m.blocks.count, 3);
    check_str("SIB24 last", m.blocks.row[2].name, "SIB24");

    cell->nr.offer_state = cell->nr.list_state = LTE_SI_READ;
    cell->nr.sib2.count = cell->nr.sib2.nr_offered[0] = 1;
    cell->nr.sib24.count = 3;
    cell->nr.sib24.frequency[0] =
        (struct lte_nr_frequency){ 3620640000.0, 78, 30 };
    cell->nr.sib24.frequency[1] =
        (struct lte_nr_frequency){ 783750000.0, 0, 15 };
    cell->nr.sib24.frequency[2] =
        (struct lte_nr_frequency){ 2155350000.0, 1, 15 };
    m = build(796000000u);
    check_str("offered", m.nr.offer, "offered");
    check_int("it can be asked again", m.sib1_can_read_again, 1);
    check_int("three frequencies", m.nr.count, 3);
    check_str("with their band", m.nr.frequency[0].label,
              "3620.64 MHz, band 78, 30 kHz");
    check_str("or without", m.nr.frequency[1].label, "783.75 MHz, 15 kHz");
    check_str("to be opened", m.nr.frequency[1].refused, "");
    check_str("or not", m.nr.frequency[2].refused,
              "out of this receiver's reach");
    ctx.receiver_mode = 0;
    m = build(796000000u);
    check_str("a recording opens none", m.nr.frequency[0].refused,
              "a recording holds one tuning");

    m = build(801000000u);
    check_int("another carrier's are gone", m.nr.count + m.blocks.count, 0);
    check_str("and its offer", m.nr.offer, "--");

    lte.scan.found_count = 1;
    lte.scan.found[0].nr = cell->nr;
    lte.scan.found[0].sib1 = cell->message;
    m = build(796000000u);
    check_str("a scan's row says it too", m.found[0].nr.offer, "offered");
    check_int("and names them", m.found[0].nr.count, 3);
}

int main(void) {
    test_what_it_says_of_5g();
    test_the_cells_of_the_carrier();
    test_the_tuned_band_is_not_the_picked_band();
    test_the_analysis_charts_are_carried();
    test_a_cell_that_will_not_speak_is_its_own_answer();
    test_the_marker_claims_only_what_was_found();
    test_the_scan_says_what_it_would_cost();
    test_no_cell_carries_no_cell();
    test_the_crystal_error_is_the_receivers();
    test_statistics_travel_only_when_they_belong_to_a_cell();
    test_the_broadcast_reports_what_is_transmitted();
    test_findings_come_already_worded();
    test_the_scan_rows_travel_clamped();
    test_a_row_says_whose_it_is();
    test_an_empty_table_says_why();
    test_an_operator_belongs_to_its_cell();
    return check_report("what the LTE screen says, decided without a screen");
}
