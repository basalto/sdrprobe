#include "check.h"

#include "model/nr_view_model.h"

#include <string.h>

/*
 * What the 5G screen says, decided without a screen: where a scan is, why
 * there is nothing to show, and why a cell has no operator.
 */

static struct nr_band_scan scan;
static struct nr_view_context ctx;
static struct nr_view_model said;

#define GSCN 7930                    /* 3620.64 MHz */

static void begin(void) {
    memset(&scan, 0, sizeof(scan));
    memset(&ctx, 0, sizeof(ctx));
    ctx.band = nr_band_for_number(78);
    ctx.centre_hz = nr_gscn_hz(GSCN);
    ctx.receiver_mode = ctx.can_start = ctx.can_ask_sib1 = 1;
}

static struct nr_found_cell *cell(int gscn, int pci, float pss) {
    struct nr_cell found;

    memset(&found, 0, sizeof(found));
    found.pci = pci;
    found.pss = pss;
    return nr_scan_add(&scan.list, gscn, &found);
}

static void read_it(struct nr_found_cell *found) {
    found->cell.reads = 1;
    /* A message that says there is a SIB1: any offset below 24. */
    found->cell.mib.subcarrier_offset = 4;
}

static const struct nr_view_model *build(void) {
    nr_view_model_build(&scan, &ctx, &said);
    return &said;
}

static void test_before_a_scan(void) {
    begin();
    check_str("what it costs", build()->note,
              "Press Scan: 49 tunings, about 29 s.");
    check_int("no scan", said.scanning, 0);
    check_int("no cell", said.cell_count, 0);
    check_int("no mark", said.mark_count, 0);

    ctx.can_start = 0;
    check_true("a receiver that cannot is told what it takes",
               strstr(build()->note, "15.36 MS/s") != NULL);
    ctx.receiver_mode = 0;
    check_true("and a recording what it has to be",
               strstr(build()->note, "recording") != NULL);
    ctx.can_start = 1;
    check_true("or that it is one tuning",
               strstr(build()->note, "one tuning") != NULL);

    strcpy(scan.problem, "The scan ended because the receiver was moved.");
    check_str("a scan that failed says why", build()->note, scan.problem);
    check_int("and stands out", said.ended_badly, 1);
}

static void test_where_a_scan_is(void) {
    begin();
    scan.band = ctx.band;
    scan.phase = NR_SCAN_SWEEP;
    scan.tunings = 49;
    scan.tuning = 1;
    scan.gscn = nr_scan_centre(ctx.band, 1);
    check_str("in the sweep", build()->note,
              "3319.68 MHz   2 of 49   0 found");
    check_int("it runs", said.scanning, 1);
    scan.gscn = GSCN;
    scan.phase = NR_SCAN_CONFIRM;
    check_true("asking again", strstr(build()->note, "3620.64") != NULL);
    scan.phase = NR_SCAN_WHOSE;
    check_true("and whose", strstr(build()->note, "whose") != NULL);

    scan.phase = NR_SCAN_IDLE;
    cell(GSCN, 190, 0.3f);
    scan.list.dropped = 2;
    check_str("when it is over", build()->note,
              "1 cell found, 2 not heard again");
    scan.stopped = 1;
    check_true("and stopped", !strncmp(build()->note, "Stopped. ", 9));
}

static void test_whose_a_cell_is(void) {
    struct nr_found_cell *found;

    begin();
    scan.band = ctx.band;
    scan.phase = NR_SCAN_WHOSE;
    found = cell(GSCN, 190, 0.3f);
    check_str("not read: nothing to say", build()->cell[0].operators, "--");
    check_str("nor settled", said.cell[0].broadcast, "still to be asked");
    scan.phase = NR_SCAN_IDLE;
    check_str("and never will be", build()->cell[0].broadcast,
              "the scan ended first");
    found->asked = 3;
    found->agreed = 2;
    check_str("heard", build()->cell[0].broadcast, "heard, not read");

    read_it(found);
    check_str("read", build()->cell[0].broadcast, "read");
    check_str("and not asked", said.cell[0].operators,
              "the scan ended first");
    scan.phase = NR_SCAN_WHOSE;
    check_str("yet", build()->cell[0].operators, "still to be asked");
    ctx.can_ask_sib1 = ctx.receiver_mode = 0;
    check_str("by a narrow recording", build()->cell[0].operators,
              "the recording is too narrow");
    ctx.receiver_mode = 1;
    check_str("or by a slow receiver", build()->cell[0].operators,
              "the receiver samples too slowly");
    ctx.can_ask_sib1 = 1;
    found->sib1_looks = NR_SCAN_SIB1_LOOKS;
    check_str("asked", build()->cell[0].operators, "not read in 8 looks");
    check_int("that is no operator", said.cell[0].operators_read, 0);

    found->sib1.plmn_count = 2;
    strcpy(found->sib1.plmn[0].mcc, "268");
    strcpy(found->sib1.plmn[0].mnc, "03");
    strcpy(found->sib1.plmn[1].mcc, "001");
    strcpy(found->sib1.plmn[1].mnc, "001");
    check_str("both", build()->cell[0].operators, "268-03, 001-001");
    check_int("are", said.cell[0].operators_read, 1);
    for (found->sib1.plmn_count = 2; found->sib1.plmn_count < NR_PLMN_MAX;)
        found->sib1.plmn[found->sib1.plmn_count++] = found->sib1.plmn[1];
    check_size("and as many as there can be",
               strlen(build()->cell[0].operators),
               strlen("268-03") + 11 * strlen(", 001-001"));
}

static void test_the_order_and_the_marks(void) {
    int i;

    begin();
    cell(GSCN + 74, 981, 0.9f);
    cell(GSCN, 190, 0.2f);
    cell(GSCN, 402, 0.4f);
    cell(GSCN, 191, 0.3f);
    build();
    check_int("by frequency, the strongest first", said.cell[0].pci, 402);
    check_int("then", said.cell[1].pci, 191);
    check_int("then", said.cell[2].pci, 190);
    check_int("then the next frequency", said.cell[3].pci, 981);
    check_int("one mark, for the frequency in view", said.mark_count, 1);
    check_str("with its cells", said.mark[0].label, "PCI 402, 191, 190");
    check_close("where they are", said.mark[0].hz, nr_gscn_hz(GSCN), 1.0);

    cell(GSCN, 1000, 0.1f);
    cell(GSCN, 1001, 0.09f);
    cell(GSCN, 1002, 0.08f);
    check_str("four of them and no more", build()->mark[0].label,
              "PCI 402, 191, 190, 1000 and more");

    begin();
    for (i = 0; i < NR_SCAN_MAX_FOUND; i++)
        cell(GSCN - 20 + i, i, 0.1f);
    check_int("a full list is all there", build()->cell_count,
              NR_SCAN_MAX_FOUND);
    check_int("and the marks are the ones near the tuning", said.mark_count,
              NR_VIEW_MODEL_MARKS);
    check_close("from one end", said.mark[0].hz, nr_gscn_hz(GSCN - 3), 1.0);
}

int main(void) {
    test_before_a_scan();
    test_where_a_scan_is();
    test_whose_a_cell_is();
    test_the_order_and_the_marks();
    return check_report("the 5G screen's scan, cells and operators");
}
