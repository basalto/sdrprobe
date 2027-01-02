#include "check.h"

#include "tech/nr_scan_session.h"

#include <math.h>
#include <string.h>

/*
 * A 5G band scan, look by look, with no receiver and no samples. The search
 * and the SIB1 reader are stood in for: cells are where `there` says, and read
 * when it says so.
 */

#define GSCN 7930                    /* 3620.64 MHz, band 78 */

static struct nr_scan_session scan;
static struct { int gscn, pci, reads, operator, heard; } there[4];
static int there_count, by_name, wide_looks;

int nr_cell_search_all(const float *i_samples, const float *q_samples,
                       size_t pair_count, int spacing_khz,
                       const double *references, int count,
                       const struct nr_known_cell *known, int known_count,
                       struct nr_cell *cells, int max_cells) {
    int i, k, found = 0;

    (void)i_samples; (void)q_samples; (void)max_cells;
    check_size("a look is four periods", pair_count,
               4 * nr_period_samples(spacing_khz));
    by_name = known_count;
    for (k = 0; k < known_count; k++)
        check_true("a cell asked for by name has one", known[k].pci > 0);
    for (k = 0; k < count; k++)
        for (i = 0; i < there_count; i++) {
            struct nr_cell *cell = &cells[found];

            if (nr_gscn_at(scan.centre_hz + references[k]) != there[i].gscn ||
                there[i].heard-- <= 0)
                continue;
            memset(cell, 0, sizeof(*cell));
            cell->pci = there[i].pci;
            cell->reads = there[i].reads;
            cell->spacing_khz = cell->mib.common_spacing_khz = spacing_khz;
            cell->reference_hz = references[k];
            found++;
        }
    return found;
}

int nr_whose(const struct nr_whose_look *look, const struct nr_cell *cells,
             int count, struct nr_scan_list *list,
             struct nr_whose_asked asked[2 * NR_WHOSE_CELLS_MAX]) {
    int k, i;

    wide_looks++;
    nr_scan_sib1_looked(list, nr_gscn_at(look->centre_hz +
                                         look->references[0]),
                        look->ended_at);
    for (k = 0; k < count; k++) {
        memset(&asked[k], 0, sizeof(asked[k]));
        asked[k].pci = cells[k].pci;
        for (i = 0; i < there_count; i++)
            if (there[i].pci == cells[k].pci && there[i].operator)
                nr_scan_find(list, there[i].gscn, there[i].pci)
                    ->sib1.plmn_count = 1;
    }
    return count;
}

static void on_air(int gscn, int pci, int reads, int operator, int heard) {
    there[there_count].gscn = gscn;
    there[there_count].pci = pci;
    there[there_count].reads = reads;
    there[there_count].operator = operator;
    there[there_count++].heard = heard;
}

static void begin(int only_gscn, int receiver, int asks_sib1) {
    there_count = wide_looks = by_name = 0;
    nr_scan_session_begin(&scan, nr_band_for_number(78), only_gscn, receiver,
                          asks_sib1);
}

/* One look wherever it wants one. Returns the rate it asked for, or 0 once it
   is over. */
static uint32_t look(struct nr_scan_heard *heard) {
    static float samples[1];
    struct nr_scan_look taken;
    double centre_hz;
    uint32_t rate_hz;

    if (!nr_scan_session_next(&scan, &centre_hz, &rate_hz))
        return 0;
    memset(&taken, 0, sizeof(taken));
    taken.i = taken.q = samples;
    taken.spacing_khz = 30;
    taken.tuned_hz = hertz_of(centre_hz);
    if (rate_hz == NR_WIDE_RATE_HZ)
        taken.wide_i = taken.wide_q = samples;
    nr_scan_session_look(&scan, &taken, heard);
    return rate_hz;
}

static int run_out(void) {
    struct nr_scan_heard heard;
    int looks = 0;

    while (look(&heard) && looks < 1000)
        looks++;
    return looks;
}

static void test_the_three_passes(void) {
    struct nr_scan_heard heard;
    int looks = 0;

    begin(0, 1, 1);
    on_air(GSCN, 190, 4, 1, 99);        /* reads, and says whose */
    on_air(GSCN, 191, 4, 0, 99);        /* reads, and never says */
    on_air(GSCN + 74, 85, 0, 0, 99);    /* comes back, and never reads */
    on_air(GSCN + 90, 7, 0, 0, 1);      /* chance */
    while (scan.phase == NR_SCAN_SWEEP && look(&heard) == NR_SAMPLE_RATE_HZ)
        looks++;
    check_int("every tuning once, and the first to ask again", looks,
              nr_scan_tunings(nr_band_for_number(78)) + 1);
    check_int("all of them listed", scan.list.count, 4);
    check_int("and asked for by name since", by_name, 4);
    run_out();
    check_int("it is over", nr_scan_session_running(&scan), 0);
    check_int("one did not come back", scan.list.dropped, 1);
    check_int("three are left", scan.list.count, 3);
    check_int("the wide looks went on for the silent one", wide_looks,
              NR_SCAN_SIB1_LOOKS);
    check_str("which is unread", nr_sib1_standing_name(nr_scan_sib1_standing(
                  nr_scan_find(&scan.list, GSCN, 191))), "unread");
    check_str("the other read", nr_sib1_standing_name(nr_scan_sib1_standing(
                  nr_scan_find(&scan.list, GSCN, 190))), "read");
    check_str("with nothing to complain of", scan.problem, "");
}

static void test_without_the_wider_rate(void) {
    begin(0, 1, 0);
    on_air(GSCN, 190, 4, 1, 99);
    run_out();
    check_int("nobody is asked whose they are", wide_looks, 0);
    check_str("and it says so", nr_sib1_standing_name(nr_scan_sib1_standing(
                  &scan.list.found[0])), "unasked");
}

static void test_one_frequency(void) {
    struct nr_scan_heard heard;
    double centre_hz;
    uint32_t rate_hz;

    begin(GSCN, 1, 0);
    check_int("it goes somewhere", nr_scan_session_next(&scan, &centre_hz,
                                                        &rate_hz), 1);
    check_close("to that one", centre_hz, nr_gscn_hz(GSCN), 1.0);
    check_int("at the search's rate", (int)rate_hz, NR_SAMPLE_RATE_HZ);
    look(&heard);
    check_int("nothing there", heard.count, 0);
    check_int("three looks, and it is over", run_out() + 1,
              NR_SCAN_ONLY_LOOKS);
}

static void test_how_it_ends_early(void) {
    struct nr_scan_heard heard;

    begin(0, 0, 0);
    nr_scan_session_give_up(&scan, NULL);
    check_true("a recording with no look in it is too short",
               strstr(scan.problem, "too short") != NULL);

    begin(0, 0, 0);
    on_air(nr_gscn_at(nr_scan_centre_hz(nr_band_for_number(78), 0)), 5, 0, 0,
           1);
    look(&heard);
    nr_scan_session_give_up(&scan, NULL);
    check_str("one that ended after a look is not", scan.problem, "");
    check_str("and what it could not settle is unasked",
              nr_standing_name(nr_scan_standing(&scan.list.found[0])),
              "unasked");
    check_int("still listed", scan.list.count, 1);

    begin(0, 1, 1);
    nr_scan_session_give_up(&scan, "first");
    nr_scan_session_give_up(&scan, "second");
    check_str("the first reason stays", scan.problem, "first");
    check_int("no look after it", (int)look(&heard), 0);

    begin(0, 1, 1);
    nr_scan_session_stop(&scan);
    check_int("stopped", scan.stopped, 1);
    check_str("is not a failure", scan.problem, "");
    nr_scan_session_clear(&scan);
    nr_scan_session_stop(&scan);
    check_int("and one that is not running cannot be", scan.stopped, 0);
}

/* A look for SIB1 waits for its place in the cycle, and no other does. */
static void test_when_a_look_is_due(void) {
    struct nr_scan_heard heard;

    begin(0, 1, 1);
    on_air(GSCN, 190, 4, 0, 99);
    check_close("a look of the sweep is due now",
                nr_scan_session_due(&scan, 5.0), 5.0, 1e-9);
    while (!wide_looks)
        look(&heard);
    scan.list.found[0].sib1_looked_at = 5.0;
    check_close("the next wide one is a step further round",
                nr_scan_session_due(&scan, 5.05), 5.1, 1e-9);
}

int main(void) {
    test_the_three_passes();
    test_without_the_wider_rate();
    test_one_frequency();
    test_how_it_ends_early();
    test_when_a_look_is_due();
    return check_report("the 5G scan's passes, one look after another");
}
