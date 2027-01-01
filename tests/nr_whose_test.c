/*
 * Whose the cells of one 5G look are, asked of recordings: the search names
 * them, and the order of reading, taking out and asking again is what is under
 * test. nr_view_test.c has the same order over planted answers.
 */
#include "check.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/capture_sidecar.h"
#include "core/device_profile.h"
#include "core/sdr_dsp.h"
#include "tech/lte_dsp.h"
#include "tech/nr_sib1.h"
#include "tech/nr_whose.h"

#define PAIRS (NR_SCAN_LOOK_PAIRS * (NR_WIDE_RATE_HZ / NR_SAMPLE_RATE_HZ))
#define ENDED 12.5

static float *i, *q, *magnitude, *narrow_i, *narrow_q;
static uint8_t *raw;
static double references[NR_SCAN_PER_TUNING];
static struct nr_cell cells[NR_WHOSE_CELLS_MAX];
static struct nr_scan_list list;
static struct nr_whose_asked asked[2 * NR_WHOSE_CELLS_MAX];
static struct nr_whose_look look;
static int found, times;

/* The first look of a recording and its cells. Returns 0 when it is not here. */
static int take(const char *path, int band_number, double centre_hz) {
    const struct nr_band *band = nr_band_for_number(band_number);
    size_t narrow = nr_scan_look_pairs(band->spacing_khz), got;
    struct capture_sidecar about;
    struct device_profile device;
    FILE *file = fopen(path, "rb");

    if (!file) {
        check_skip(path);
        return 0;
    }
    check_int("its sidecar", capture_sidecar_read(path, &about), 0);
    device = device_profile_capture(path, about.format, about.full_scale,
                                    centre_hz, NR_WIDE_RATE_HZ);
    got = fread(raw, 1, PAIRS * 4, file);
    fclose(file);
    check_size("80 ms", got, PAIRS * 4);
    sdr_dsp_convert_iq(&device, raw, got, i, q, magnitude, PAIRS);
    lte_decimate(i, q, PAIRS, (int)(PAIRS / narrow), narrow_i, narrow_q,
                 narrow);
    look.i = i;
    look.q = q;
    look.pairs = PAIRS;
    look.centre_hz = centre_hz;
    look.references = references;
    look.reference_count = nr_scan_references(band, centre_hz, references);
    look.ended_at = ENDED;
    found = nr_cell_search_all(narrow_i, narrow_q, narrow, band->spacing_khz,
                               references, look.reference_count, NULL, 0,
                               cells, NR_WHOSE_CELLS_MAX);
    memset(&list, 0, sizeof(list));
    nr_scan_take(&list, centre_hz, cells, found);
    return 1;
}

static void ask(void) {
    times = nr_whose(&look, cells, found, &list, asked);
}

static struct nr_found_cell *listed(int pci) {
    int k;

    for (k = 0; k < list.count; k++)
        if (list.found[k].cell.pci == pci)
            return &list.found[k];
    return NULL;
}

static int asked_of(int pci) {
    int k, count = 0;

    for (k = 0; k < times; k++)
        count += asked[k].pci == pci;
    return count;
}

static void check_says(int pci, const char *network) {
    struct nr_found_cell *cell = listed(pci);

    check_msg(cell != NULL, "cell %d is not listed\n", pci);
    if (!cell)
        return;
    check_int("one operator at least", cell->sib1.plmn_count > 0, 1);
    check_str("in Portugal", cell->sib1.plmn[0].mcc, "268");
    check_str("whose", cell->sib1.plmn[0].mnc, network);
    check_int("one look at it", cell->sib1_looks, 1);
    check_close("which ended then", cell->sib1_looked_at, ENDED, 1e-9);
}

static void test_every_cell_of_a_look(void) {
    if (!take("testfiles/nr_n78_control.bin", 78, 3619e6))
        return;
    ask();
    check_says(190, "03");
    check_says(191, "03");
    check_says(402, "03");

    /* All of them have said: there is nothing left to ask, or to take out. */
    ask();
    check_int("asked no more", times, 0);

    if (!take("testfiles/nr_n28_control.bin", 28, 783.75e6))
        return;
    ask();
    check_says(190, "03");
    check_says(191, "03");
}

/* 146's SIB1 is under 144's, in the same slot and blocks. */
static void test_one_under_another(const char *path) {
    int k;

    if (!take(path, 28, 760.95e6))
        return;
    ask();
    check_says(144, "06");
    check_says(146, "06");
    for (k = 0; k < times && asked[k].pci != 144; k++)
        ;
    check_true("144's was taken out",
               k < times && asked[k].read && asked[k].removed > 0);
}

/* Named before the one over it, it is asked again after that has gone. */
static void test_the_one_under_first(void) {
    int k, n;

    if (!take("testfiles/nr_n28_loud_symbol.bin", 28, 760.95e6))
        return;
    for (k = 0; k < found && cells[k].pci != 146; k++)
        ;
    for (n = 0; n < found && cells[n].pci != 144; n++)
        ;
    check_true("both are there", k < found && n < found);
    if (k == found || n == found)
        return;
    if (k > n) {
        struct nr_cell swap = cells[k];

        cells[k] = cells[n];
        cells[n] = swap;
    }
    ask();
    check_int("asked twice", asked_of(146), 2);
    check_says(146, "06");
    check_says(144, "06");
}

/* 144 said so in an earlier look, and its SIB1 is as loud in this one. */
static void test_one_that_has_said(void) {
    struct nr_found_cell *loud;
    int k;

    if (!take("testfiles/nr_n28_loud_symbol.bin", 28, 760.95e6))
        return;
    loud = listed(144);
    check_true("144 is there", loud != NULL);
    if (!loud)
        return;
    loud->sib1.plmn_count = 1;
    strcpy(loud->sib1.plmn[0].mnc, "99");
    ask();
    check_says(146, "06");
    check_int("144 is read once more", asked_of(144), 1);
    check_str("and what it said stays", loud->sib1.plmn[0].mnc, "99");

    /* With nobody under it there is no need. */
    take("testfiles/nr_n28_loud_symbol.bin", 28, 760.95e6);
    for (k = 0; k < list.count; k++)
        list.found[k].sib1.plmn_count = 1;
    ask();
    check_int("nobody is asked", times, 0);
}

/* A cell that does not read is asked again only when something went out. */
static void test_nothing_to_take_out(void) {
    size_t n;
    int k;

    if (!take("testfiles/nr_n78_control.bin", 78, 3619e6))
        return;
    for (n = 0; n < PAIRS; n++)
        i[n] = q[n] = 0.0f;
    ask();
    check_int("each is asked once", times, 3);
    for (k = 0; k < times; k++)
        check_int("and says nothing", asked[k].read, 0);
    check_int("the look counts all the same", listed(190)->sib1_looks, 1);
}

int main(void) {
    i = malloc(PAIRS * sizeof(*i));
    q = malloc(PAIRS * sizeof(*q));
    magnitude = malloc(PAIRS * sizeof(*magnitude));
    narrow_i = malloc(NR_SCAN_LOOK_PAIRS * sizeof(*narrow_i));
    narrow_q = malloc(NR_SCAN_LOOK_PAIRS * sizeof(*narrow_q));
    raw = malloc(PAIRS * 4);
    if (!i || !q || !magnitude || !narrow_i || !narrow_q || !raw)
        return 1;
    test_every_cell_of_a_look();
    test_one_under_another("testfiles/nr_n28_loud_symbol.bin");
    test_one_under_another("testfiles/nr_n28_passed_by.bin");
    test_the_one_under_first();
    test_one_that_has_said();
    test_nothing_to_take_out();
    free(i);
    free(q);
    free(magnitude);
    free(narrow_i);
    free(narrow_q);
    free(raw);
    return check_report("whose the cells of one 5G look are");
}
