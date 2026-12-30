/* The 5G band scan's arithmetic: where it looks and what it keeps. */
#include "check.h"
#include "tech/nr_scan.h"

/* 38.104's own numbers for the band's ends, in both directions. */
static void test_raster(void) {
    int gscn;

    check_close("GSCN 7499", nr_gscn_hz(7499), 3000e6, 0.5);
    check_close("the band's lowest", nr_gscn_hz(7711), 3305.28e6, 0.5);
    check_close("and highest", nr_gscn_hz(8051), 3794.88e6, 0.5);
    for (gscn = 7711; gscn <= 8051; gscn++)
        check_int("there and back", nr_gscn_at(nr_gscn_hz(gscn)), gscn);
    check_true("no band 77", !nr_band_for_number(77));
}

/* Every place a block may be is looked at in exactly one tuning, with the
   whole sequence inside the part of the span the filters leave flat. */
static void test_every_reference_once(void) {
    const struct nr_band *band = nr_band_for_number(78);
    int seen[400] = { 0 };
    int t, k, gscn;

    for (t = 0; t < nr_scan_tunings(band); t++) {
        double centre = nr_gscn_hz(nr_scan_centre(band, t));
        double references[NR_SCAN_PER_TUNING];
        int count = nr_scan_references(band, centre, references);

        check_true("a tuning looks at something", count > 0);
        for (k = 0; k < count; k++) {
            check_msg(fabs(references[k]) + 64 * NR_SUBCARRIER_HZ <=
                          0.4 * NR_SAMPLE_RATE_HZ + 100e3,
                      "%.0f Hz is out of the flat span\n", references[k]);
            seen[nr_gscn_at(centre + references[k]) - band->gscn_low]++;
        }
    }
    for (gscn = 0; gscn <= band->gscn_high - band->gscn_low; gscn++)
        check_int("looked at once", seen[gscn], 1);
}

static void test_which_receivers(void) {
    const struct nr_band *band = nr_band_for_number(78);

    check_true("a B210", nr_band_reachable(band, 70e6, 6e9, 61.44e6));
    check_true("not an RTL-SDR", !nr_band_reachable(band, 24e6, 1766e6, 3.2e6));
    check_true("not one that is too slow",
               !nr_band_reachable(band, 70e6, 6e9, 10e6));
    check_true("nor one that stops halfway",
               !nr_band_reachable(band, 70e6, 3.6e9, 61.44e6));
}

/* A capture may be tuned anywhere, and off the raster. */
static void test_a_tuning_off_the_raster(void) {
    double references[NR_SCAN_PER_TUNING];
    const struct nr_band *band = nr_band_for_number(78);
    int k, count = nr_scan_references(band, 3564e6, references), found = 0;

    for (k = 0; k < count; k++)
        found += fabs(3564e6 + references[k] - 3564.48e6) < 1.0;
    check_int("3564.48 is within reach of 3564", found, 1);
    check_int("nothing in LTE band 20",
              nr_scan_references(band, 806e6, references), 0);
}

static struct nr_cell cell_of(int pci, float pss) {
    struct nr_cell cell = { 0 };

    cell.pci = pci;
    cell.pss = pss;
    return cell;
}

static void test_what_stays(void) {
    static struct nr_scan_list list;
    const double centre = 3564e6;
    struct nr_cell swept[2] = { cell_of(158, 0.5f), cell_of(700, 0.1f) };
    struct nr_cell again[2] = { cell_of(158, 0.6f), cell_of(33, 0.1f) };
    int gscn = nr_gscn_at(3564.48e6);

    swept[0].reference_hz = swept[1].reference_hz = 480e3;
    again[0].reference_hz = again[1].reference_hz = 480e3;
    nr_scan_take(&list, centre, swept, 2);
    nr_scan_take(&list, centre, swept, 1);
    check_int("a cell is listed once", list.count, 2);
    check_int("at its frequency", list.found[0].gscn, gscn);
    check_true("and is asked about", !nr_scan_answered(&list, gscn));

    nr_scan_ask_again(&list, gscn, again, 2);
    check_int("one the sweep missed joins", list.count, 3);
    check_int("at the same frequency", list.found[2].gscn, gscn);
    nr_scan_ask_again(&list, gscn, again, 1);
    check_true("two are still in question", !nr_scan_answered(&list, gscn));
    nr_scan_settle(&list);
    check_int("one came back twice", list.count, 1);
    check_int("it is the real one", list.found[0].cell.pci, 158);
    check_close("as its best look had it", list.found[0].cell.pss, 0.6, 1e-6);
    check_int("and the others are counted", list.dropped, 2);
}

/* A broadcast that reads settles it: no more looks, and it stays however few
   times it was seen. */
static void test_a_read_settles_it(void) {
    static struct nr_scan_list list;
    struct nr_cell cell = cell_of(158, 0.5f), louder = cell_of(158, 0.9f);
    int gscn = nr_gscn_at(3564.48e6);

    cell.reads = 3;
    cell.mib.control_set = 12;
    nr_scan_take(&list, 3564.48e6, &cell, 1);
    check_true("nothing to ask", nr_scan_answered(&list, gscn));
    /* A louder look that did not read must not take the message away. */
    nr_scan_ask_again(&list, gscn, &louder, 1);
    check_close("the louder look is kept", list.found[0].cell.pss, 0.9, 1e-6);
    check_int("and the reads", list.found[0].cell.reads, 3);
    check_int("and the message", list.found[0].cell.mib.control_set, 12);
    nr_scan_settle(&list);
    check_int("it stays on one sighting", list.count, 1);
}

int main(void) {
    test_raster();
    test_every_reference_once();
    test_which_receivers();
    test_a_tuning_off_the_raster();
    test_what_stays();
    test_a_read_settles_it();
    return check_report("the 5G raster, its tunings, and which cells stay");
}
