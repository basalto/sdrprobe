/*
 * The 5G cell search over cells planted in noise.
 *
 * What this cannot say is that the sequences are 5G's: the cells are planted
 * with the search's own. check-pipelines says that, over a recording.
 */
#include <string.h>

#include "check.h"
#include "tech/lte_dsp.h"
#include "tech/lte_gold.h"
#include "tech/nr_dsp.h"

#define PAIRS (4 * NR_PERIOD_SAMPLES)

static float air_i[PAIRS], air_q[PAIRS];
static unsigned int seed;
/* What is planted, 15 or 30: how fast the samples are. */
static int spacing = 30;

/* One draw to a statement: two in an argument list have no order. */
static float uniform(void) {
    seed = seed * 1664525u + 1013904223u;
    return (float)(seed >> 8) / 16777216.0f - 0.5f;
}

static float noise(void) {
    float sum = 0.0f;
    int k;

    for (k = 0; k < 6; k++)
        sum += uniform();
    return sum;
}

static void quiet(unsigned int from, float level) {
    size_t n;

    seed = from;
    for (n = 0; n < PAIRS; n++) {
        air_i[n] = level * noise();
        air_q[n] = level * noise();
    }
}

/* One symbol with its prefix, its useful part at `start`. */
static void plant_symbol(const float *values, long start, double hz,
                         float level) {
    float re[NR_SYMBOL_SAMPLES] = { 0 }, im[NR_SYMBOL_SAMPLES] = { 0 };
    int n;

    for (n = 0; n < NR_SEQUENCE_LENGTH; n++)
        re[(n - 64 + NR_SYMBOL_SAMPLES) % NR_SYMBOL_SAMPLES] = values[n];
    lte_fft(re, im, NR_SYMBOL_SAMPLES, 1);
    for (n = -36; n < NR_SYMBOL_SAMPLES; n++) {
        int from = (n + NR_SYMBOL_SAMPLES) % NR_SYMBOL_SAMPLES;
        long at = start + n;
        double turn = 2.0 * M_PI * hz * (double)at / nr_rate_hz(spacing);
        float c = (float)cos(turn), s = (float)sin(turn);

        if (at < 0 || at >= PAIRS)
            continue;
        air_i[at] += level * (re[from] * c - im[from] * s);
        air_q[at] += level * (re[from] * s + im[from] * c);
    }
}

static void plant(int pci, double hz, long at, float level) {
    float pss[NR_SEQUENCE_LENGTH], sss[NR_SEQUENCE_LENGTH];
    long p;

    nr_pss_sequence(pci % 3, pss);
    nr_sss_sequence(pci / 3, pci % 3, sss);
    for (p = at; p < PAIRS; p += NR_PERIOD_SAMPLES) {
        plant_symbol(pss, p, hz, level);
        plant_symbol(sss, p + NR_PSS_TO_SSS, hz, level);
    }
}

static const struct nr_cell *named(const struct nr_cell *cells, int count,
                                   int pci) {
    int i;

    for (i = 0; i < count; i++)
        if (cells[i].pci == pci)
            return &cells[i];
    return NULL;
}

/* The first values worked out by hand from 38.211's recursions, and what a
   maximal-length sequence must do whatever its recursion. */
static void test_sequences(void) {
    static const int first[12] = { 1, -1, -1, 1, -1, -1, -1, -1, 1, 1, -1, -1 };
    float a[NR_SEQUENCE_LENGTH], b[NR_SEQUENCE_LENGTH];
    int n, shift, sum = 0;

    nr_pss_sequence(0, a);
    for (n = 0; n < 12; n++)
        check_int("the primary's opening", (long)a[n], first[n]);
    for (n = 0; n < NR_SEQUENCE_LENGTH; n++)
        sum += (int)a[n];
    check_int("one more of one sign", sum, -1);
    for (shift = 1; shift < NR_SEQUENCE_LENGTH; shift++) {
        sum = 0;
        for (n = 0; n < NR_SEQUENCE_LENGTH; n++)
            sum += (int)(a[n] * a[(n + shift) % NR_SEQUENCE_LENGTH]);
        check_int("nothing like itself shifted", sum, -1);
    }
    nr_pss_sequence(2, b);
    for (n = 0; n < NR_SEQUENCE_LENGTH; n++)
        check_int("the third is shifted 86", (long)b[n],
                  (long)a[(n + 86) % NR_SEQUENCE_LENGTH]);
}

/* 1008 cells, none like another: a wrong shift would make two the same. */
static void test_identities_are_distinct(void) {
    static float all[NR_PCI_COUNT][NR_SEQUENCE_LENGTH];
    int a, b, n, worst = 0;

    for (a = 0; a < NR_PCI_COUNT; a++)
        nr_sss_sequence(a / 3, a % 3, all[a]);
    for (a = 0; a < NR_PCI_COUNT; a++)
        for (b = a + 1; b < NR_PCI_COUNT; b++) {
            float sum = 0.0f;

            for (n = 0; n < NR_SEQUENCE_LENGTH; n++)
                sum += all[a][n] * all[b][n];
            if (abs((int)sum) > worst)
                worst = abs((int)sum);
        }
    check_msg(worst < NR_SEQUENCE_LENGTH / 2,
              "two identities agree on %d of 127\n", worst);
}

static void test_cells_come_back(void) {
    /* One of each primary sequence, at the ends of the numbering and between,
       at frequencies off their reference and places across the period. */
    static const struct {
        int pci;
        double reference, offset;
        long at;
    } cases[] = {
        { 0, 0.0, 0.0, 5000 },
        { 1007, 4.32e6, 3000.0, 123457 },
        { 158, 480e3, -9000.0, 41931 },
        { 403, -4.32e6, 12500.0, 306000 },   /* over the period's end */
    };
    size_t k;

    for (k = 0; k < sizeof(cases) / sizeof(cases[0]); k++) {
        struct nr_cell cells[8];
        double references[2];
        int count;
        const struct nr_cell *cell;

        references[0] = cases[k].reference;
        references[1] = cases[k].reference + (k & 1 ? -1.44e6 : 1.44e6);
        /* Quiet enough for a bias in the offset to show: at the noise of
           the other cases it is good to about 450 Hz and no better. */
        quiet(7 + (unsigned int)k, 0.004f);
        plant(cases[k].pci, cases[k].reference + cases[k].offset, cases[k].at,
              0.6f);
        count = nr_cell_search(air_i, air_q, PAIRS, 30, references, 2, cells, 8,
                               NULL);
        cell = named(cells, count, cases[k].pci);
        check_msg(cell && cell == cells, "cell %d is not first of %d\n",
                  cases[k].pci, count);
        if (!cell)
            continue;
        check_close("at its reference", cell->reference_hz,
                    cases[k].reference, 0.5);
        check_close("its offset", cell->offset_hz, cases[k].offset, 400.0);
        check_close("its place", cell->at_seconds * NR_SAMPLE_RATE_HZ,
                    (double)cases[k].at, 4.0);
    }
}

/* Two cells of an operator share a frequency, and may share a root. */
static void test_two_on_one_frequency(void) {
    struct nr_cell cells[8];
    double reference = 0.0;
    int count;

    quiet(3, 0.02f);
    plant(402, 1500.0, 60000, 0.6f);
    plant(191, 1500.0, 75360, 0.5f);
    plant(981, 1500.0, 200000, 0.4f);
    count = nr_cell_search(air_i, air_q, PAIRS, 30, &reference, 1, cells, 8,
                           NULL);
    check_true("402", named(cells, count, 402) != NULL);
    check_true("191", named(cells, count, 191) != NULL);
    check_true("981, on 402's primary sequence",
               named(cells, count, 981) != NULL);
    check_int("and strongest first", count ? cells[0].pci : -1, 402);
    count = nr_cell_search(air_i, air_q, PAIRS, 30, &reference, 1, cells, 1,
                           NULL);
    check_int("room for one", count, 1);
    check_int("keeps the strongest", cells[0].pci, 402);
}

/*
 * A whole block, reference signal and message, planted half a sample late so
 * the channel turns across it, and read back from the samples. The reference
 * signal is written out here a second time, from the standard, rather than
 * taken from the search.
 */
static void plant_grid(float grid_re[4][240], float grid_im[4][240], long start,
                       double hz, float level) {
    int symbol, k, n;

    for (symbol = 0; symbol < 4; symbol++) {
        float re[NR_SYMBOL_SAMPLES] = { 0 }, im[NR_SYMBOL_SAMPLES] = { 0 };

        for (k = 0; k < 240; k++) {
            double turn = -2.0 * M_PI * 0.5 * k / NR_SYMBOL_SAMPLES;
            float c = (float)cos(turn), s = (float)sin(turn);
            int bin = (k - 120 + NR_SYMBOL_SAMPLES) % NR_SYMBOL_SAMPLES;

            re[bin] = grid_re[symbol][k] * c - grid_im[symbol][k] * s;
            im[bin] = grid_re[symbol][k] * s + grid_im[symbol][k] * c;
        }
        lte_fft(re, im, NR_SYMBOL_SAMPLES, 1);
        for (n = -36; n < NR_SYMBOL_SAMPLES; n++) {
            int from = (n + NR_SYMBOL_SAMPLES) % NR_SYMBOL_SAMPLES;
            long at = start + symbol * 548L + n;
            double turn = 2.0 * M_PI * hz * (double)at / nr_rate_hz(spacing);
            float c = (float)cos(turn), s = (float)sin(turn);

            if (at < 0 || at >= PAIRS)
                continue;
            air_i[at] += level * (re[from] * c - im[from] * s);
            air_q[at] += level * (re[from] * s + im[from] * c);
        }
    }
}

static void plant_block(const struct nr_mib *mib, int pci, long start,
                        double hz, float level) {
    float re[4][240] = { { 0 } }, im[4][240] = { { 0 } };
    float pss[NR_SEQUENCE_LENGTH], sss[NR_SEQUENCE_LENGTH];
    float soft[NR_MIB_SOFT_BITS];
    uint8_t c[288];
    int symbol, k, bit = 0, dmrs = 0;
    /* With four blocks to choose from, the reference signal's third bit is
       the half of the frame instead (38.211 section 7.4.1.4.1). */
    int index = mib->block_index +
                (spacing == 15 && mib->second_half ? 4 : 0);
    uint32_t from = 2048u * (uint32_t)(index + 1) * (uint32_t)(pci / 4 + 1) +
                    64u * (uint32_t)(index + 1) + (uint32_t)(pci % 4);

    nr_pss_sequence(pci % 3, pss);
    nr_sss_sequence(pci / 3, pci % 3, sss);
    nr_mib_encode(mib, pci, soft);
    lte_gold_sequence(from, 288, c);
    for (k = 0; k < NR_SEQUENCE_LENGTH; k++) {
        re[0][56 + k] = pss[k];
        re[2][56 + k] = sss[k];
    }
    for (symbol = 1; symbol < 4; symbol++)
        for (k = 0; k < 240; k++) {
            if (symbol == 2 && k >= 48 && k < 192)
                continue;
            if (k % 4 == pci % 4) {
                re[symbol][k] = (c[dmrs] ? -1.0f : 1.0f) * 0.70711f;
                im[symbol][k] = (c[dmrs + 1] ? -1.0f : 1.0f) * 0.70711f;
                dmrs += 2;
            } else {
                re[symbol][k] = soft[bit] * 0.70711f;
                im[symbol][k] = soft[bit + 1] * 0.70711f;
                bit += 2;
            }
        }
    plant_grid(re, im, start, hz, level);
}

static void test_the_broadcast_reads(void) {
    struct nr_mib said = { 1020, 1, 5, 8, 30, 3, 12, 5, 0, 1 };
    struct nr_cell cells[4];
    double reference = 1.44e6;
    int count, p;

    quiet(11, 0.02f);
    for (p = 0; p < 4; p++) {
        /* Two frames to a period, and past the top of the count. */
        said.frame_number = (1020 + 2 * p) % 1024;
        plant_block(&said, 703, 90000L + p * NR_PERIOD_SAMPLES,
                    reference + 900.0, 0.6f);
    }
    count = nr_cell_search(air_i, air_q, PAIRS, 30, &reference, 1, cells, 4,
                           NULL);
    check_int("one cell", count, 1);
    if (count < 1)
        return;
    check_int("read in every period",
              nr_broadcast_read(air_i, air_q, PAIRS, &cells[0]), 4);
    check_true("saying what was sent last",
               !memcmp(&cells[0].mib, &said, sizeof(said)));
    check_int("the last frame", cells[0].mib.frame_number, 2);
    check_int("the block's index", cells[0].mib.block_index, 5);
    check_int("the half", cells[0].mib.second_half, 1);

    /* The sequences alone, with no message around them. */
    quiet(12, 0.02f);
    plant(703, reference, 90000, 0.6f);
    count = nr_cell_search(air_i, air_q, PAIRS, 30, &reference, 1, cells, 4,
                           NULL);
    check_int("still a cell", count, 1);
    check_int("with nothing to read",
              nr_broadcast_read(air_i, air_q, PAIRS, &cells[0]), 0);
}

/* The other spacing: half the rate, half the samples to a period, and four
   blocks to choose from. */
static void test_a_block_of_15_khz(void) {
    struct nr_mib said = { 1020, 1, 2, 31, 15, 2, 0, 0, 0, 1 };
    size_t pairs = 4 * nr_period_samples(15);
    double reference = -100e3;
    struct nr_cell cells[4];
    int count, p, half;

    check_int("7.68 MS/s", nr_rate_hz(15), 7680000);
    check_size("20 ms of it", nr_period_samples(15), 153600);
    spacing = 15;
    for (half = 0; half < 2; half++) {
        quiet(21, 0.02f);
        said.second_half = half;
        for (p = 0; p < 4; p++) {
            said.frame_number = (1020 + 2 * p) % 1024;
            plant_block(&said, 930, 90000L + p * 153600L, reference - 700.0,
                        0.6f);
        }
        count = nr_cell_search(air_i, air_q, pairs, 15, &reference, 1, cells,
                               4, NULL);
        check_int("one cell", count, 1);
        if (count < 1)
            break;
        check_int("930", cells[0].pci, 930);
        check_int("with its spacing", cells[0].spacing_khz, 15);
        check_close("its offset in hertz", cells[0].offset_hz, -700.0, 200.0);
        check_close("its place in seconds", cells[0].at_seconds,
                    90000.0 / 7680000.0, 1e-6);
        check_int("read in every period",
                  nr_broadcast_read(air_i, air_q, pairs, &cells[0]), 4);
        check_true("saying what was sent",
                   !memcmp(&cells[0].mib, &said, sizeof(said)));
    }
    /* At its reference's neighbour, 100 kHz off, it is not heard. */
    reference += 100e3;
    check_int("nor is it at the next reference",
              nr_cell_search(air_i, air_q, pairs, 15, &reference, 1, cells, 4,
                             NULL), 0);
    spacing = 30;
}

/* The mean power of what quiet() makes, per sample, both parts. */
static double noise_power(float level) {
    /* Six uniform draws of variance 1/12 to a part. */
    return 2.0 * 0.5 * level * level;
}

static void test_what_a_cell_looks_like(void) {
    static struct nr_measure one, two;
    struct nr_mib said = { 100, 0, 6, 4, 30, 2, 12, 5, 0, 1 };
    static const float full_scale = 100.0f;
    static const float levels[] = { 0.0005f, 0.02f, 0.035f };
    double reference = 0.0, inside = 0.0;
    struct nr_cell cells[4];
    int count, p, k, best, wrong, level;

    for (level = 0; level < 3; level++) {
        double expected;

        quiet(31 + (unsigned int)level, levels[level]);
        for (p = 0; p < 4; p++) {
            said.frame_number = 100 + 2 * p;
            plant_block(&said, 191, 90000L + p * NR_PERIOD_SAMPLES, 0.0, 1.0f);
        }
        count = nr_cell_search(air_i, air_q, PAIRS, 30, &reference, 1, cells,
                               4, NULL);
        check_int("found", count >= 1 ? cells[0].pci : -1, 191);
        if (count < 1)
            return;
        nr_broadcast_read(air_i, air_q, PAIRS, &cells[0]);
        check_int("measured", nr_cell_measure(air_i, air_q, PAIRS, full_scale,
                                              &cells[0], &one), 1);
        /* The planting's transform divides by its length, so a subcarrier
           comes back with a power of one, and noise with one part for each
           of the 512 samples. */
        check_close("its level", one.level_dbfs,
                    -20.0 * log10(full_scale * NR_SYMBOL_SAMPLES), 0.6);
        expected = -10.0 * log10(NR_SYMBOL_SAMPLES *
                                 noise_power(levels[level]));
        /* A quiet one is as good as the channel estimate, not the noise. */
        if (level > 0)
            check_close("over its noise", one.snr_db, expected, 1.0);
        else
            check_true("far over its noise", one.snr_db > 25.0f);
    }
    check_true("it read at each", cells[0].reads == 4);

    quiet(41, 0.0005f);
    for (p = 0; p < 4; p++)
        plant_block(&said, 191, 90000L + p * NR_PERIOD_SAMPLES, 0.0, 1.0f);
    nr_cell_search(air_i, air_q, PAIRS, 30, &reference, 1, cells, 4, NULL);
    nr_broadcast_read(air_i, air_q, PAIRS, &cells[0]);
    nr_cell_measure(air_i, air_q, PAIRS, full_scale, &cells[0], &one);

    for (k = best = 0; k < NR_PROFILE_COUNT; k++)
        if (one.profile[k] > one.profile[best])
            best = k;
    check_close("the primary peaks in the middle", best, 96.0, 3.0);
    check_close("as high as the search had it", one.profile[best],
                cells[0].pss, 0.05);
    check_true("and is gone at the edge", one.profile[0] < 0.3f);
    for (k = best = 0; k < NR_N_ID_1_COUNT; k++)
        if (one.identity[k] > one.identity[best])
            best = k;
    check_int("the identity's own bar is the highest", best, 191 / 3);
    check_close("as the search had it", one.identity[best], cells[0].sss,
                1e-4);
    for (k = best = 0; k < NR_MIB_BLOCKS; k++)
        if (one.index_fit[k] > one.index_fit[best])
            best = k;
    check_int("and so is the block's", best, 6);
    for (k = 0; k < NR_SYNC_BLOCK_SUBCARRIERS; k++)
        inside += fabs(one.channel_db[k]) < 0.5;
    check_close("a flat channel is flat", inside, 240.0, 0.0);
    for (k = wrong = 0; k < NR_BROADCAST_ELEMENTS; k++)
        wrong += fabs(fabs(one.element_i[k]) - M_SQRT1_2) > 0.1 ||
                 fabs(fabs(one.element_q[k]) - M_SQRT1_2) > 0.1;
    check_int("four clean clusters", wrong, 0);

    /* The same air, received half as strongly by the numbers. */
    nr_cell_measure(air_i, air_q, PAIRS, 2.0f * full_scale, &cells[0], &two);
    check_close("a level is against full scale", two.level_dbfs,
                one.level_dbfs - 6.02, 0.01);
    check_close("a ratio is not", two.snr_db, one.snr_db, 1e-4);

    cells[0].at_seconds = 1.0;
    check_int("no block, no measurement",
              nr_cell_measure(air_i, air_q, PAIRS, full_scale, &cells[0],
                              &one), 0);
    check_int("and it says so", one.valid, 0);
}

/* The same cell from two directions is one cell. */
static void test_beams_are_one_cell(void) {
    struct nr_cell cells[8];
    double reference = 0.0;
    int count;

    quiet(5, 0.02f);
    plant(59, 0.0, 60000, 0.4f);
    plant(59, 0.0, 75360, 0.6f);
    count = nr_cell_search(air_i, air_q, PAIRS, 30, &reference, 1, cells, 8,
                           NULL);
    check_int("listed once", count, 1);
    check_close("where it is strongest", cells[0].at_seconds *
                NR_SAMPLE_RATE_HZ, 75360.0, 4.0);
}

/*
 * Chance names an identity now and then, about one look in 25, which is why
 * the scan asks again. What it must not do is name one twice.
 */
static void test_noise(void) {
    double references[7];
    int seen[NR_PCI_COUNT] = { 0 };
    int look, k, named_by_chance = 0;

    for (k = 0; k < 7; k++)
        references[k] = (k - 3) * 1.44e6;
    for (look = 0; look < 6; look++) {
        struct nr_cell cells[8];
        int count;

        quiet(100 + (unsigned int)look, 1.0f);
        count = nr_cell_search(air_i, air_q, PAIRS, 30, references, 7, cells, 8,
                               NULL);
        for (k = 0; k < count; k++)
            check_int("not the same one twice", seen[cells[k].pci]++, 0);
        named_by_chance += count;
    }
    check_msg(named_by_chance <= 2, "%d cells in six looks at noise\n",
              named_by_chance);
}

static void test_refusals(void) {
    struct nr_cell cells[2];
    double reference = 0.0;

    memset(air_i, 0, sizeof(air_i));
    memset(air_q, 0, sizeof(air_q));
    check_int("silence has no cell",
              nr_cell_search(air_i, air_q, PAIRS, 30, &reference, 1, cells, 2,
                             NULL), 0);
    check_int("less than one period",
              nr_cell_search(air_i, air_q, NR_PERIOD_SAMPLES - 1, 30,
                             &reference, 1, cells, 2, NULL), -1);
}

/* Cells of one mast: 144, and under it 146 and 149, which share a root. 0 is a
   level for one that is not there. */
static void plant_mast(unsigned int draw, float under, float other) {
    struct nr_mib mib = { 0 };
    int p;

    mib.common_spacing_khz = 15;
    mib.first_dmrs_symbol = 2;
    mib.block_index = 3;
    quiet(draw, 0.005f);
    for (p = 0; p < 4; p++) {
        long start = 60000 + p * (long)nr_period_samples(15);

        mib.frame_number = 912 + 2 * p;
        plant_block(&mib, 144, start, 500.0, 0.6f);
        if (under > 0.0f)
            plant_block(&mib, 146, start, 500.0, under);
        if (other > 0.0f)
            plant_block(&mib, 149, start, 500.0, other);
    }
}

static int search_mast(const struct nr_known_cell *known, int known_count,
                       struct nr_cell *cells, int max) {
    static const double reference = 0.0;

    return nr_cell_search_all(air_i, air_q, PAIRS / 2, 15, &reference, 1,
                              known, known_count, cells, max);
}

/*
 * Blocks that begin together. Where the plain search stops naming the weaker
 * cell is between 0.29 and 0.33 of these levels and depends on the draw, and
 * where its broadcast stops reading is 0.27, so this counts over that range.
 */
static void test_cells_of_one_mast(void) {
    static const struct nr_known_cell known[] = {
        { 146, 0.0 }, { 59, 0.0 }, { 146, 1.2e6 }
    };
    const double reference = 0.0;
    struct nr_cell cells[8];
    const struct nr_cell *under;
    int step, count, plain = 0, all = 0, unnamed = 0, named_there = 0;
    unsigned int draw;

    spacing = 15;
    for (draw = 11; draw < 15; draw++) {
        for (step = 0; step < 6; step++) {
            plant_mast(draw, 0.28f + 0.01f * (float)step, 0.0f);
            count = nr_cell_search(air_i, air_q, PAIRS / 2, 15, &reference, 1,
                                   cells, 8, NULL);
            check_true("the stronger one is found",
                       named(cells, count, 144) != NULL);
            plain += named(cells, count, 146) != NULL;
            count = search_mast(NULL, 0, cells, 8);
            under = named(cells, count, 146);
            check_int("nothing that is not there", count, under ? 2 : 1);
            if (!under)
                continue;
            all += under->reads > 0;
            check_int("its broadcast says so", under->mib.block_index, 3);
            check_true("weaker", under->pss < cells[0].pss);
            check_close("at the same place", under->at_seconds,
                        cells[0].at_seconds, 1e-5);
        }

        plant_mast(draw, 0.0f, 0.0f);
        check_int("nothing beside one alone, whatever it is asked for",
                  search_mast(known, 3, cells, 8), 1);

        /* 149 is then the likeliest of their root, and 146 reads only when
           somebody asks for it. */
        plant_mast(draw, 0.35f, 0.4f);
        count = search_mast(NULL, 0, cells, 8);
        unnamed += named(cells, count, 146) != NULL;
        count = search_mast(known + 2, 1, cells, 8);
        unnamed += named(cells, count, 146) != NULL;
        count = search_mast(known, 2, cells, 8);
        named_there += named(cells, count, 146) != NULL;
        check_true("and the other is still found",
                   named(cells, count, 149) != NULL);
        check_int("no room, none", search_mast(known, 2, cells, 1), 1);
    }
    check_msg(plain <= 16, "the plain search names it in %d of 24\n", plain);
    check_msg(all >= 22, "read beside the other in %d of 24\n", all);
    check_int("by the likeliest alone, or known at another frequency", unnamed,
              0);
    check_int("by name", named_there, 4);
    check_int("what the search refuses is refused",
              nr_cell_search_all(air_i, air_q, 10, 15, &reference, 1, NULL, 0,
                                 cells, 8), -1);
    spacing = 30;
}

int main(void) {
    test_sequences();
    test_identities_are_distinct();
    test_cells_come_back();
    test_two_on_one_frequency();
    test_the_broadcast_reads();
    test_a_block_of_15_khz();
    test_what_a_cell_looks_like();
    test_beams_are_one_cell();
    test_cells_of_one_mast();
    test_noise();
    test_refusals();
    return check_report("5G cells from samples: the sequences and the search");
}
