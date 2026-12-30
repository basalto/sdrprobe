/*
 * 5G's control channel out of samples: planted ones, where every look's place
 * is known, and three cells recorded on air.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "core/capture_sidecar.h"
#include "core/sdr_dsp.h"
#include "tech/lte_dsp.h"
#include "tech/nr_scan.h"
#include "tech/nr_sib1.h"

#define PAIRS (2 * NR_SCAN_LOOK_PAIRS)      /* 80 ms */
#define FRAME 307200L
#define SLOT 15360L
#define LOOKS 32

static float *air_i, *air_q;
static struct nr_control_look looks[LOOKS];

/* One slot's control symbols, written from the standard's description. `at` is
   the first sample of the slot and `middle_hz` the middle of the set. */
static void plant(const struct nr_assignment *assignment, int control_set,
                  int pci, int slot, int first_symbol,
                  const struct nr_control_candidate *candidate, long at,
                  double middle_hz) {
    struct nr_control_set set;
    uint8_t in_use[NR_CONTROL_BLOCKS_MAX];
    float soft[NR_CONTROL_SOFT_MAX];
    int l, k, n, bit = 0;

    nr_control_set_from(control_set, &set);
    nr_control_blocks(&set, pci, candidate, in_use);
    nr_assignment_encode(assignment, &set, pci, candidate, soft);
    for (l = first_symbol; l < first_symbol + set.symbols; l++) {
        float re[1024] = { 0 }, im[1024] = { 0 };
        float p_re[3 * NR_CONTROL_BLOCKS_MAX], p_im[3 * NR_CONTROL_BLOCKS_MAX];
        long start = at + 88 + l * 1096L;

        nr_control_dmrs(&set, pci, slot, l, p_re, p_im);
        for (k = 0; k < 12 * set.blocks; k++) {
            int bin = (k - 6 * set.blocks + 1024) % 1024;

            if (!in_use[k / 12])
                continue;
            if (k % 4 == 1) {
                re[bin] = p_re[k / 4];
                im[bin] = p_im[k / 4];
            } else {
                re[bin] = soft[bit++] * 0.70711f;
                im[bin] = soft[bit++] * 0.70711f;
            }
        }
        lte_fft(re, im, 1024, 1);
        for (n = -72; n < 1024; n++) {
            double turn = 2.0 * M_PI * middle_hz * (double)(start + n) /
                          NR_WIDE_RATE_HZ;
            float c = (float)cos(turn), s = (float)sin(turn);
            int from = (n + 1024) % 1024;

            if (start + n < 0 || start + n >= (long)PAIRS)
                continue;
            air_i[start + n] += re[from] * c - im[from] * s;
            air_q[start + n] += re[from] * s + im[from] * c;
        }
    }
}

/* What the search would say of a cell whose frame `number` begins at sample
   `frame`: the block read was in a later period than the first. */
static struct nr_cell cell_with(int control_set, int search_space, int index,
                                long frame, int number) {
    struct nr_cell cell = { 0 };

    cell.pci = 402;
    cell.reference_hz = 1.64e6;
    cell.offset_hz = -200.0;
    cell.periods = 4;
    cell.reads = 2;
    cell.mib_period = 1;
    cell.mib.frame_number = (number + 2) % 1024;
    cell.mib.block_index = index;
    cell.mib.subcarrier_offset = 4;
    cell.mib.common_spacing_khz = 30;
    cell.mib.control_set = control_set;
    cell.mib.search_space = search_space;
    cell.at_seconds = (double)(frame + index / 2 * SLOT + 88 +
                               (index % 2 ? 8 : 2) * 1096L) / NR_WIDE_RATE_HZ;
    return cell;
}

/* 3.6 MHz down to the block's first subcarrier, 60 kHz of offset, and the
   blocks below. */
static double middle_of(const struct nr_cell *cell) {
    struct nr_control_set set;

    nr_control_set_from(cell->mib.control_set, &set);
    return cell->reference_hz + cell->offset_hz - 3.6e6 - 60e3 -
           set.below * 360e3 + set.blocks * 180e3;
}

static int look_for(const struct nr_cell *cell) {
    return nr_control_find(air_i, air_q, PAIRS, cell, looks, LOOKS);
}

static void quiet(void) {
    memset(air_i, 0, PAIRS * sizeof(*air_i));
    memset(air_q, 0, PAIRS * sizeof(*air_q));
}

static void test_a_planted_message(void) {
    /* One symbol, two and three; an even block and an odd one that comes after
       it, or that has a slot of its own. */
    static const struct {
        int control_set, search_space, index, slot, symbol;
        struct nr_control_candidate at;
    } cases[] = {
        { 12, 5, 1, 10, 1, { 4, 4 } },
        { 14, 2, 3, 7, 0, { 16, 0 } },
        { 5, 5, 5, 12, 3, { 8, 0 } },
    };
    struct nr_assignment sent = { 3, 20, 1, 0, 2, 1, 0, 0 };
    size_t c;

    for (c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        const long frame = 100000;
        struct nr_cell cell = cell_with(cases[c].control_set,
                                        cases[c].search_space, cases[c].index,
                                        frame, 1022);
        int count, k, read = 0;

        quiet();
        /* In the second of the frames it may be in, past the count's top. */
        plant(&sent, cases[c].control_set, 402, cases[c].slot, cases[c].symbol,
              &cases[c].at, frame + 2 * FRAME + cases[c].slot * SLOT,
              middle_of(&cell));
        count = look_for(&cell);
        check_int("two looks to each of four frames", count, 8);
        for (k = 0; k < count; k++) {
            if (!looks[k].read)
                continue;
            read++;
            check_int("frame", looks[k].frame_number, 0);
            check_int("slot", looks[k].slot, cases[c].slot);
            check_int("place", (int)looks[k].at,
                      (int)(frame + 2 * FRAME + cases[c].slot * SLOT));
            check_int("elements", looks[k].candidate.elements,
                      cases[c].at.elements);
            check_true("every field",
                       !memcmp(&looks[k].assignment, &sent, sizeof(sent)));
            check_msg(looks[k].fit > 0.9f, "fit %.2f\n", looks[k].fit);
        }
        check_int("read once", read, 1);
    }
}

/* From the last slot of a frame the look after is in the next. */
static void test_a_slot_past_the_frame(void) {
    struct nr_cell cell = cell_with(12, 6, 5, 100000, 40);
    int count;

    quiet();
    count = look_for(&cell);
    check_true("looks", count >= 2);
    check_int("the last slot", looks[0].slot, 19);
    check_int("of the frame", looks[0].frame_number, 40);
    check_int("then the first", looks[1].slot, 0);
    check_int("of the next", looks[1].frame_number, 41);
    check_int("half a millisecond on",
              (int)(looks[1].at - looks[0].at), (int)SLOT);
}

/* A block sent in odd frames, and a control channel in even ones. */
static void test_a_block_in_odd_frames(void) {
    struct nr_cell cell = cell_with(12, 5, 0, 100000, 41);
    int count, k;

    quiet();
    count = look_for(&cell);
    check_true("looks", count >= 6);
    for (k = 0; k < count; k++)
        check_int("in even frames", looks[k].frame_number % 2, 0);
    check_int("a frame on, or back", (int)((looks[0].at + 2 * FRAME - 100000) %
                                           (2 * FRAME)),
              (int)(FRAME + 10 * SLOT));
}

static void test_what_it_will_not_look_for(void) {
    struct nr_cell cell = cell_with(12, 5, 0, 100000, 40);

    quiet();
    check_true("this one it does", look_for(&cell) > 0);
    cell.reads = 0;
    check_int("no message read", look_for(&cell), -1);
    cell.reads = 1;
    cell.mib.subcarrier_offset = 24;
    check_int("no SIB1 sent", look_for(&cell), -1);
    cell.mib.subcarrier_offset = 4;
    cell.mib.common_spacing_khz = 15;
    check_int("another spacing", look_for(&cell), -1);
    cell.mib.common_spacing_khz = 30;
    cell.reference_hz = 9e6;
    check_int("past the edge", look_for(&cell), -1);
}

/* 80 ms in which each of three cells says it once. The frames, the slots and
   the parity are the network's own, and nothing here is shared with it. */
static void test_on_air(void) {
    static const struct {
        int pci, frame, slot, first_block, blocks, time;
    } said[] = {
        { 190, 432, 10, 0, 30, 0 },
        { 191, 434, 12, 12, 30, 0 },
        { 402, 434, 10, 0, 42, 1 },
    };
    const char *path = "testfiles/nr_n78_control.bin";
    double references[NR_SCAN_PER_TUNING];
    struct nr_cell cells[8];
    struct capture_sidecar about;
    struct device_profile device;
    float *ni, *nq, *magnitude;
    uint8_t *raw;
    FILE *file = fopen(path, "rb");
    size_t bytes = PAIRS * 4, got;
    int count, found, c;

    if (!file) {
        check_skip(path);
        return;
    }
    raw = malloc(bytes);
    ni = malloc(NR_SCAN_LOOK_PAIRS * sizeof(*ni));
    nq = malloc(NR_SCAN_LOOK_PAIRS * sizeof(*nq));
    magnitude = malloc(PAIRS * sizeof(*magnitude));
    check_int("its sidecar", capture_sidecar_read(path, &about), 0);
    device = device_profile_capture(path, about.format, about.full_scale,
                                    NR_WIDE_RATE_HZ, 3619000000u);
    got = fread(raw, 1, bytes, file);
    fclose(file);
    check_size("80 ms", got, bytes);
    sdr_dsp_convert_iq(&device, raw, got, air_i, air_q, magnitude, PAIRS);
    lte_decimate(air_i, air_q, PAIRS, 2, ni, nq, NR_SCAN_LOOK_PAIRS);
    count = nr_scan_references(nr_band_for_number(78), 3619e6, references);
    found = nr_cell_search(ni, nq, NR_SCAN_LOOK_PAIRS, references, count,
                           cells, 8, NULL);
    for (c = 0; c < 3; c++) {
        int n, k, read = 0, taken = 0;

        for (n = 0; n < found && cells[n].pci != said[c].pci; n++)
            ;
        check_msg(n < found, "cell %d is not there\n", said[c].pci);
        if (n == found)
            continue;
        nr_broadcast_read(ni, nq, NR_SCAN_LOOK_PAIRS, &cells[n]);
        taken = look_for(&cells[n]);
        for (k = 0; k < taken; k++) {
            const struct nr_assignment *g = &looks[k].assignment;

            if (!looks[k].read)
                continue;
            read++;
            check_int("frame", looks[k].frame_number, said[c].frame);
            check_int("slot", looks[k].slot, said[c].slot);
            check_int("first block", g->first_block, said[c].first_block);
            check_int("blocks", g->blocks, said[c].blocks);
            check_int("when", g->time_allocation, said[c].time);
            check_int("how coded", g->modulation_coding, 1);
            check_int("it is SIB1", g->other_information, 0);
            check_int("nothing in the spare bits", g->reserved, 0);
        }
        check_int("said once", read, 1);
    }
    free(raw);
    free(ni);
    free(nq);
    free(magnitude);
}

int main(void) {
    air_i = malloc(PAIRS * sizeof(*air_i));
    air_q = malloc(PAIRS * sizeof(*air_q));
    if (!air_i || !air_q)
        return 1;
    test_a_planted_message();
    test_a_slot_past_the_frame();
    test_a_block_in_odd_frames();
    test_what_it_will_not_look_for();
    test_on_air();
    free(air_i);
    free(air_q);
    return check_report("how a 5G cell says SIB1 is sent, planted and on air");
}
