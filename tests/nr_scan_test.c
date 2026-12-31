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

    /* Three of them to every 1.2 MHz below 3 GHz. */
    check_close("GSCN 2", nr_gscn_hz(2), 1.25e6, 0.5);
    check_close("GSCN 7498", nr_gscn_hz(7498), 2999.05e6, 0.5);
    check_close("where cell 930 is", nr_gscn_hz(1902), 760.95e6, 0.5);
    check_close("and 913", nr_gscn_hz(5388), 2155.35e6, 0.5);
    check_close("and 285", nr_gscn_hz(6514), 2605.45e6, 0.5);
    for (gscn = 2; gscn <= 7600; gscn++) {
        check_int("there and back", nr_gscn_at(nr_gscn_hz(gscn)), gscn);
        check_int("a little under", nr_gscn_at(nr_gscn_hz(gscn) - 4e4), gscn);
        check_int("a little over", nr_gscn_at(nr_gscn_hz(gscn) + 4e4), gscn);
    }
}

/* The blocks of each lie inside the band they are for (38.104 table 5.2-1). */
static void test_the_bands(void) {
    static const struct { int band, spacing; double low, high; } cases[] = {
        { 1, 15, 2110e6, 2170e6 }, { 3, 15, 1805e6, 1880e6 },
        { 7, 15, 2620e6, 2690e6 }, { 28, 15, 758e6, 803e6 },
        { 38, 30, 2570e6, 2620e6 }, { 78, 30, 3300e6, 3800e6 }
    };
    int k;

    for (k = 0; k < NR_BANDS_MAX; k++) {
        const struct nr_band *band = nr_band_at(k);
        double half = 120.0 * 1e3 * cases[k].spacing;

        check_int("by number", band->band, cases[k].band);
        check_true("found by it", nr_band_for_number(cases[k].band) == band);
        check_int("its spacing", band->spacing_khz, cases[k].spacing);
        check_msg(nr_gscn_hz(band->gscn_low) - half >= cases[k].low &&
                      nr_gscn_hz(band->gscn_low) - half < cases[k].low + 2e6,
                  "band %d does not begin at its lower edge\n", band->band);
        check_msg(nr_gscn_hz(band->gscn_high) + half <= cases[k].high &&
                      nr_gscn_hz(band->gscn_high) + half > cases[k].high - 2e6,
                  "band %d does not end at its upper edge\n", band->band);
    }
    check_true("and no more", !nr_band_at(NR_BANDS_MAX));
}

/* Every place a block may be is looked at in exactly one tuning, with the
   whole sequence inside the part of the span the filters leave flat. */
static void test_every_reference_once(void) {
    int b;

    for (b = 0; b < NR_BANDS_MAX; b++) {
        const struct nr_band *band = nr_band_at(b);
        double subcarrier = 1e3 * band->spacing_khz;
        int seen[400] = { 0 };
        int t, k, gscn;

        for (t = 0; t < nr_scan_tunings(band); t++) {
            double centre = nr_scan_centre_hz(band, t);
            double references[NR_SCAN_PER_TUNING];
            int count = nr_scan_references(band, centre, references);

            check_true("a tuning looks at something", count > 0);
            for (k = 0; k < count; k++) {
                check_msg(fabs(references[k]) + 64 * subcarrier <
                              0.5 * nr_rate_hz(band->spacing_khz),
                          "%.0f Hz: its sequences are not all received\n",
                          references[k]);
                seen[nr_gscn_at(centre + references[k]) - band->gscn_low]++;
            }
        }
        for (gscn = 0; gscn <= band->gscn_high - band->gscn_low; gscn++)
            check_int("looked at once", seen[gscn], 1);
    }
}

/* A frequency an LTE cell names, and whether the 5G tab can look there. */
static void test_a_frequency_from_elsewhere(void) {
    static const int all[] = { 1, 3, 7, 28, 38, 78 }, low[] = { 28 };
    int gscn = 0;

    check_true("in band 78", nr_band_holding(3620.64e6, &gscn) ==
                                 nr_band_for_number(78));
    check_int("at", gscn, 7930);
    check_true("in band 28", nr_band_holding(783.75e6, &gscn) ==
                                 nr_band_for_number(28));
    check_close("at", nr_gscn_hz(gscn), 783.75e6, 0.5);
    check_true("not off the raster", !nr_band_holding(3620.9e6, &gscn));
    check_true("nor in a band it has not", !nr_band_holding(4500e6, &gscn));
    check_true("nor nowhere", !nr_band_holding(0.0, &gscn));

    check_str("no reason not to",
              nr_frequency_refused(3620.64e6, 30, 1, all, 6), "");
    check_str("a recording", nr_frequency_refused(3620.64e6, 30, 0, all, 6),
              "a recording holds one tuning");
    check_str("another band", nr_frequency_refused(4500e6, 30, 1, all, 6),
              "the 5G tab does not cover this band");
    check_str("between two places", nr_frequency_refused(3600e6, 30, 1, all, 6),
              "not one of the places the 5G tab looks in this band");
    check_str("another spacing", nr_frequency_refused(783.75e6, 30, 1, all, 6),
              "the 5G tab does not look for this spacing here");
    check_str("too far", nr_frequency_refused(3620.64e6, 30, 1, low, 1),
              "out of this receiver's reach");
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

    cell.spacing_khz = 30;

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
    check_true("at the rate", nr_capture_rate_ok(15.36e6, 15.36e6));
    check_true("saying nothing", nr_capture_rate_ok(0.0, 15.36e6));
    check_true("an LTE one", !nr_capture_rate_ok(1.92e6, 15.36e6));
    check_true("a wide one said to be narrow",
               !nr_capture_rate_ok(30.72e6, 15.36e6));
    check_true("the search's rate",
               nr_scan_rate_ok(nr_band_for_number(78), 15.36e6));
    check_true("and the one for SIB1",
               nr_scan_rate_ok(nr_band_for_number(78), 30.72e6));
    check_true("and no other",
               !nr_scan_rate_ok(nr_band_for_number(78), 1.92e6));
    check_true("half that at 15 kHz",
               nr_scan_rate_ok(nr_band_for_number(28), 7.68e6));
    check_true("and the one for SIB1, which is the same",
               nr_scan_rate_ok(nr_band_for_number(28), 30.72e6));
    check_true("and twice its own",
               nr_scan_rate_ok(nr_band_for_number(28), 15.36e6));
    check_true("which will not do at 30",
               !nr_scan_rate_ok(nr_band_for_number(78), 7.68e6));
    check_true("a B210 can go wider",
               nr_scan_can_ask_sib1(1, 61.44e6, 15.36e6));
    check_true("a receiver at its limit cannot",
               !nr_scan_can_ask_sib1(1, 20e6, 15.36e6));
    check_true("a wide capture can", nr_scan_can_ask_sib1(0, 30.72e6, 30.72e6));
    check_true("a narrow one cannot",
               !nr_scan_can_ask_sib1(0, 61.44e6, 15.36e6));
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
    /* And one the first look of a sweep heard and a later one read. */
    {
        struct nr_scan_list twice = { 0 };
        struct nr_cell unread = cell;

        unread.reads = 0;
        nr_scan_take(&twice, 3564.48e6, &unread, 1);
        nr_scan_take(&twice, 3564.48e6, &cell, 1);
        check_int("a later look of the sweep counts", nr_scan_next(&twice), -1);
        check_int("with what it read", twice.found[0].cell.mib.control_set, 12);
    }
    /* A louder look that did not read must not take the message away. */
    nr_scan_ask_again(&list, gscn, &louder, 1);
    check_close("the louder look is kept", list.found[0].cell.pss, 0.9, 1e-6);
    check_int("and the reads", list.found[0].cell.reads, 3);
    check_int("and the message", list.found[0].cell.mib.control_set, 12);
    nr_scan_settle(&list);
    check_int("it stays on one sighting", list.count, 1);
}

/* A cell that read and says it sends SIB1. */
static struct nr_cell reading(int pci) {
    struct nr_cell cell = cell_of(pci, 0.5f);

    cell.reads = 1;
    cell.mib.common_spacing_khz = 30;
    return cell;
}

static void test_whose_each_is(void) {
    static struct nr_scan_list list;
    struct nr_cell first = reading(190), second = reading(59);
    struct nr_cell silent = reading(33), unread = cell_of(700, 0.2f);
    struct nr_found_cell *known;
    int here = nr_gscn_at(3620.64e6), there = nr_gscn_at(3564.48e6), k;

    silent.mib.subcarrier_offset = 31;
    check_true("sends one", nr_mib_has_sib1(&first.mib));
    check_true("sends none", !nr_mib_has_sib1(&silent.mib));
    nr_scan_take(&list, 3620.64e6, &first, 1);
    nr_scan_take(&list, 3564.48e6, &second, 1);
    nr_scan_take(&list, 3727.20e6, &silent, 1);
    nr_scan_take(&list, 3727.20e6, &unread, 1);
    check_int("not asked yet", nr_scan_sib1_standing(&list.found[0]),
              NR_SIB1_UNASKED);
    check_int("none to ask for", nr_scan_sib1_standing(&list.found[2]),
              NR_SIB1_ABSENT);

    check_int("one frequency", nr_scan_next_sib1(&list), here);
    nr_scan_sib1_looked(&list, here, 1.0);
    check_int("then the other", nr_scan_next_sib1(&list), there);
    check_int("a scan stopped here has not settled it",
              nr_scan_sib1_standing(&list.found[0]), NR_SIB1_UNASKED);

    known = nr_scan_sib1_cell(&list, there, &second);
    check_true("the entry of that cell", known == &list.found[1]);
    known->sib1.plmn_count = 1;
    check_int("read", nr_scan_sib1_standing(known), NR_SIB1_READ);

    for (k = 1; k < NR_SCAN_SIB1_LOOKS; k++) {
        check_int("the one still not read", nr_scan_next_sib1(&list), here);
        nr_scan_sib1_looked(&list, here, 1.0);
    }
    check_int("until its looks run out", nr_scan_next_sib1(&list), -1);
    check_int("and only then", nr_scan_sib1_standing(&list.found[0]),
              NR_SIB1_UNREAD);
    nr_scan_sib1_looked(&list, there, 1.0);
    check_int("one that read counts no more", known->sib1_looks, 0);
}

/* SIB1 is asked for in a band at 15 kHz as in one at 30. */
static void test_whose_at_15(void) {
    static struct nr_scan_list list;
    struct nr_cell cell = reading(190);

    int gscn = nr_gscn_at(783.75e6), k;

    cell.spacing_khz = 15;
    nr_scan_take(&list, 783.75e6, &cell, 1);
    check_int("not with SIB1 at another spacing", nr_scan_next_sib1(&list),
              -1);
    for (k = 0; k < NR_SCAN_SIB1_LOOKS; k++)
        nr_scan_sib1_looked(&list, gscn, 1.0);
    check_int("and looks for its neighbours are none at it",
              nr_scan_sib1_standing(&list.found[0]), NR_SIB1_UNASKED);
    memset(&list, 0, sizeof(list));
    cell.mib.common_spacing_khz = 15;
    nr_scan_take(&list, 783.75e6, &cell, 1);
    check_int("asked about", nr_scan_next_sib1(&list), gscn);
}

/* A wide look sees cells the sweep did not read. Only parity lists them. */
static void test_a_wide_look_finds_more(void) {
    static struct nr_scan_list list;
    struct nr_cell weak = cell_of(652, 0.3f), chance = cell_of(12, 0.1f);
    struct nr_cell read = reading(652), missed = reading(402);
    int gscn = nr_gscn_at(3727.20e6);

    nr_scan_take(&list, 3727.20e6, &weak, 1);
    nr_scan_sib1_looked(&list, gscn, 1.0);
    nr_scan_sib1_looked(&list, gscn, 1.0);
    check_int("no look counts before it reads", list.found[0].sib1_looks, 0);
    check_true("not by being found", !nr_scan_sib1_cell(&list, gscn, &chance));
    check_int("and it is not listed", list.count, 1);
    check_true("one that reads now",
               nr_scan_sib1_cell(&list, gscn, &read) == &list.found[0]);
    check_int("and this look does", list.found[0].sib1_looks, 1);
    check_int("is read from now on", nr_scan_standing(&list.found[0]),
              NR_CELL_READ);
    read.mib.frame_number = 700;
    nr_scan_sib1_cell(&list, gscn, &read);
    check_int("read again, that counts", list.found[0].cell.reads,
              2 * read.reads);
    check_int("and the last message is kept",
              list.found[0].cell.mib.frame_number, 700);
    check_true("one the sweep missed",
               nr_scan_sib1_cell(&list, gscn, &missed) == &list.found[1]);
    check_int("has had this look", list.found[1].sib1_looks, 1);
}

/* What was heard of a cell stays its own when others are dropped. */
static void test_what_was_heard_is_kept(void) {
    static struct nr_scan_list list;
    struct nr_cell chance = cell_of(12, 0.1f), real = reading(981);
    int gscn = nr_gscn_at(3727.20e6), k;

    nr_scan_take(&list, 3727.20e6, &chance, 1);
    nr_scan_take(&list, 3727.20e6, &real, 1);
    list.found[1].heard.pci = 981;
    list.found[1].heard.count = 6;
    for (k = 0; k < NR_SCAN_CONFIRM_LOOKS; k++)
        nr_scan_ask_again(&list, gscn, NULL, 0);
    nr_scan_settle(&list);
    check_int("one is left", list.count, 1);
    check_int("with what it had", list.found[0].heard.count, 6);
    nr_scan_add(&list, gscn, &chance);
    check_int("and the next begins with none", list.found[1].heard.count, 0);
}

/* However long a look takes to come and be searched, eight at one frequency
   begin at the eight eighths of the 160 ms. */
static void test_looks_go_round_the_cycle(void) {
    static struct nr_scan_list list;
    int gscn = 1902, takes, k;

    for (takes = 80; takes < 700; takes += 7) {
        double now = 5.0;
        int seen = 0;

        memset(&list, 0, sizeof(list));
        list.count = 2;
        list.found[0].gscn = gscn;
        list.found[1].gscn = gscn + 1;
        check_close("the first when it is ready",
                    nr_scan_sib1_due(&list, gscn, now), now, 1e-9);
        for (k = 0; k < NR_SCAN_SIB1_LOOKS; k++) {
            double due = nr_scan_sib1_due(&list, gscn, now);

            check_msg(due >= now - 1e-9 && due < now + 0.16,
                      "%.3f s for a look ready at %.3f\n", due, now);
            seen |= 1 << (lround((due - 5.0) / 0.02) % 8);
            nr_scan_sib1_looked(&list, gscn, due);
            now = due + takes / 1e3;
        }
        check_int("all eight", seen, 255);
        check_close("another frequency has its own",
                    nr_scan_sib1_due(&list, gscn + 1, now), now, 1e-9);
    }
}

int main(void) {
    test_a_frequency_from_elsewhere();
    test_raster();
    test_the_bands();
    test_every_reference_once();
    test_which_receivers();
    test_a_tuning_off_the_raster();
    test_what_stays();
    test_any_two_of_three();
    test_a_scan_cut_short();
    test_taking_a_look();
    test_which_captures();
    test_a_read_settles_it();
    test_whose_each_is();
    test_whose_at_15();
    test_a_wide_look_finds_more();
    test_what_was_heard_is_kept();
    test_looks_go_round_the_cycle();
    return check_report("the 5G raster, "
                        "its tunings, which cells stay, and whose");
}
