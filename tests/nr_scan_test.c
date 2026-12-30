/* The 5G band scan's arithmetic: where it looks and what it keeps. */
#include <string.h>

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
            check_msg(fabs(references[k]) + 64 * NR_SUBCARRIER_HZ <
                          0.5 * NR_SAMPLE_RATE_HZ,
                      "%.0f Hz: its sequences are not all received\n",
                      references[k]);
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
    nr_scan_take(&list, centre, swept, 2);
    nr_scan_take(&list, centre, swept, 1);
    check_int("a cell is listed once", list.count, 2);
    check_int("at its frequency", list.found[0].gscn, gscn);

    check_int("it is asked about", nr_scan_next(&list), gscn);
    nr_scan_ask_again(&list, gscn, again, 2);
    check_int("one the sweep missed joins", list.count, 3);
    check_int("at the same frequency", list.found[2].gscn, gscn);
    check_int("and again", nr_scan_next(&list), gscn);
    nr_scan_ask_again(&list, gscn, again, 1);
    check_int("and a third time", nr_scan_next(&list), gscn);
    nr_scan_ask_again(&list, gscn, NULL, 0);
    check_int("and no more", nr_scan_next(&list), -1);
    nr_scan_settle(&list);
    check_int("one came back twice", list.count, 1);
    check_int("it is the real one", list.found[0].cell.pci, 158);
    check_int("and never read", nr_scan_standing(&list.found[0]),
              NR_CELL_UNREAD);
    check_close("as its best look had it", list.found[0].cell.pss, 0.6, 1e-6);
    check_int("and the others are counted", list.dropped, 2);
}

/* Two looks of the three are two whichever they are, and whether or not the
   sweep had seen it. */
static void test_any_two_of_three(void) {
    struct nr_cell cell = cell_of(158, 0.5f), other = cell_of(700, 0.1f);
    int gscn = nr_gscn_at(3564.48e6);
    int swept, seen;

    for (swept = 0; swept < 2; swept++)
        for (seen = 0; seen < 8; seen++) {
            static struct nr_scan_list list;
            int look, times = 0, kept;

            memset(&list, 0, sizeof(list));
            nr_scan_take(&list, 3564.48e6, swept ? &cell : &other, 1);
            for (look = 0; look < NR_SCAN_CONFIRM_LOOKS; look++) {
                times += (seen >> look) & 1;
                nr_scan_ask_again(&list, gscn, &cell, (seen >> look) & 1);
            }
            nr_scan_settle(&list);
            kept = nr_scan_find(&list, gscn, 158) != NULL;
            check_msg(kept == (times >= 2), "swept %d seen %d: kept %d\n",
                      swept, seen, kept);
        }
}

/* A capture's end or a stop is not an answer. */
static void test_a_scan_cut_short(void) {
    static struct nr_scan_list list;
    struct nr_cell first = cell_of(158, 0.5f), second = cell_of(700, 0.2f);

    nr_scan_take(&list, 3564.48e6, &first, 1);
    nr_scan_take(&list, 3727.20e6, &second, 1);
    nr_scan_ask_again(&list, nr_scan_next(&list), NULL, 0);
    check_int("the other is asked next", nr_scan_next(&list),
              nr_gscn_at(3727.20e6));
    nr_scan_settle(&list);
    check_int("nothing is dropped", list.count, 2);
    check_int("missed once, it could still come back twice",
              nr_scan_standing(&list.found[0]), NR_CELL_UNASKED);
    check_int("never asked", nr_scan_standing(&list.found[1]),
              NR_CELL_UNASKED);
    nr_scan_ask_again(&list, nr_gscn_at(3564.48e6), NULL, 0);
    check_int("missed twice, it cannot", nr_scan_standing(&list.found[0]),
              NR_CELL_GONE);
}

static void test_taking_a_look(void) {
    const double enough = NR_SCAN_LOOK_SECONDS;

    check_int("wait", nr_look_step(0, 0.5 * enough, 0, 0), NR_LOOK_WAIT);
    check_int("ready", nr_look_step(0, enough, 0, 0), NR_LOOK_READY);
    check_int("a capture's last look counts",
              nr_look_step(0, enough, 1, 1), NR_LOOK_READY);
    check_int("a break spoils what was kept",
              nr_look_step(1, enough, 0, 0), NR_LOOK_AFRESH);
    check_int("no more", nr_look_step(0, 0.5 * enough, 1, 0), NR_LOOK_NO_MORE);
    check_int("late", nr_look_step(0, 0.5 * enough, 0, 1), NR_LOOK_LATE);
}

static void test_which_captures(void) {
    check_true("at the rate", nr_capture_rate_ok(15.36e6));
    check_true("saying nothing", nr_capture_rate_ok(0.0));
    check_true("an LTE one", !nr_capture_rate_ok(1.92e6));
    check_true("tuned as said", nr_capture_tuning_ok(3619e6, 3619e6));
    check_true("saying nothing", nr_capture_tuning_ok(0.0, 3619e6));
    check_true("tuned elsewhere", !nr_capture_tuning_ok(3619e6, 3564e6));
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
    check_int("nothing to ask", nr_scan_next(&list), -1);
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
    test_any_two_of_three();
    test_a_scan_cut_short();
    test_taking_a_look();
    test_which_captures();
    test_a_read_settles_it();
    return check_report("the 5G raster, its tunings, and which cells stay");
}
