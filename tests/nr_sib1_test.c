/*
 * 5G's control channel and SIB1 out of samples: planted ones, where every
 * look's place is known, and seven cells recorded on air.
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
#include "tech/nr_sib1_message.h"

#define PAIRS (2 * NR_SCAN_LOOK_PAIRS)      /* 80 ms */
#define FRAME 307200L          /* 10 ms */
#define LOOKS 80
/* The longest symbol, which is one at 15 kHz. */
#define SYMBOL_MAX 2048

static float *air_i, *air_q;
static struct nr_control_look looks[LOOKS];

/* What is being planted: 38.211 section 5.3.1 at 30.72 MS/s. */
static int spacing = 30, symbol = 1024, prefix = 72;
static long slot_pairs = 15360;

static void plant_at(int khz) {
    spacing = khz;
    symbol = khz == 15 ? 2048 : 1024;
    prefix = khz == 15 ? 144 : 72;
    slot_pairs = khz == 15 ? 30720 : 15360;
}

/* Past its prefix. The first symbol has 16 samples more of one, and at 15 kHz
   the eighth as well. */
static long symbol_at(int l) {
    return prefix + 16 + (spacing == 15 && l >= 7 ? 16 : 0) +
           (long)l * (symbol + prefix);
}

/* One slot's control symbols, laid out and coded by the reader's own tables, so
   it shows where they were looked for and not that they are 5G's. `at` is
   the first sample of the slot and `middle_hz` the middle of the set. */
static void plant(const struct nr_assignment *assignment, int control_set,
                  int pci, int slot, int first_symbol,
                  const struct nr_control_candidate *candidate, long at,
                  double middle_hz) {
    struct nr_control_set set;
    uint8_t in_use[NR_CONTROL_BLOCKS_MAX];
    float soft[NR_CONTROL_SOFT_MAX];
    int l, k, n, bit = 0;

    nr_control_set_from(spacing, control_set, &set);
    nr_control_blocks(&set, pci, candidate, in_use);
    nr_assignment_encode(assignment, &set, pci, candidate, soft);
    for (l = first_symbol; l < first_symbol + set.symbols; l++) {
        float re[SYMBOL_MAX] = { 0 }, im[SYMBOL_MAX] = { 0 };
        float p_re[3 * NR_CONTROL_BLOCKS_MAX], p_im[3 * NR_CONTROL_BLOCKS_MAX];
        long start = at + symbol_at(l);

        nr_control_dmrs(&set, pci, slot, l, p_re, p_im);
        for (k = 0; k < 12 * set.blocks; k++) {
            int bin = (k - 6 * set.blocks + symbol) % symbol;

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
        lte_fft(re, im, symbol, 1);
        for (n = -prefix; n < symbol; n++) {
            double turn = 2.0 * M_PI * middle_hz * (double)(start + n) /
                          NR_WIDE_RATE_HZ;
            float c = (float)cos(turn), s = (float)sin(turn);
            int from = (n + symbol) % symbol;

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
    cell.spacing_khz = spacing;
    cell.reference_hz = 1.64e6;
    cell.offset_hz = -200.0;
    cell.periods = 4;
    cell.reads = 2;
    cell.mib_period = 1;
    cell.mib.frame_number = (number + 2) % 1024;
    cell.mib.block_index = index;
    cell.mib.subcarrier_offset = 4;
    cell.mib.common_spacing_khz = spacing;
    cell.mib.control_set = control_set;
    cell.mib.search_space = search_space;
    cell.at_seconds = (double)(frame + index / 2 * slot_pairs +
                               symbol_at(index % 2 ? 8 : 2)) / NR_WIDE_RATE_HZ;
    return cell;
}

/* 120 subcarriers down to the block's first, 60 kHz of offset at either
   spacing, and the blocks below. */
static double middle_of(const struct nr_cell *cell) {
    struct nr_control_set set;

    nr_control_set_from(spacing, cell->mib.control_set, &set);
    return cell->reference_hz + cell->offset_hz - 60e3 -
           (120 + 12 * set.below - 6 * set.blocks) * 1e3 * spacing;
}

static int look_for(const struct nr_cell *cell) {
    return nr_control_find(air_i, air_q, PAIRS, cell, looks, LOOKS);
}

static void quiet(void) {
    memset(air_i, 0, PAIRS * sizeof(*air_i));
    memset(air_q, 0, PAIRS * sizeof(*air_q));
}

static void test_a_planted_message(void) {
    /* One symbol, two and three. `index` is the direction the block was read
       in, and only the last case's message was sent in the same one. `looks`
       is how many different times the eight directions come to. */
    static const struct {
        int spacing, control_set, search_space, index, slot, symbol, looks;
        struct nr_control_candidate at;
    } cases[] = {
        { 30, 12, 5, 0, 10, 1, 10, { 4, 4 } },
        { 30, 12, 5, 7, 11, 0, 10, { 4, 0 } },
        { 30, 14, 2, 0, 7, 0, 9, { 16, 0 } },
        { 30, 5, 5, 5, 12, 3, 10, { 8, 0 } },
        /* Four directions, and one symbol to three of 24 to 96 blocks. */
        { 15, 7, 2, 0, 2, 0, 5, { 4, 4 } },
        { 15, 6, 8, 1, 6, 0, 8, { 8, 0 } },
        { 15, 5, 5, 3, 6, 3, 6, { 4, 8 } },
        { 15, 14, 4, 2, 8, 0, 5, { 16, 0 } },
    };
    struct nr_assignment sent = { 3, 20, 1, 0, 2, 1, 0, 0 };
    size_t c;

    for (c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        const long frame = 100000;
        struct nr_cell cell;
        int count, k, read = 0;

        plant_at(cases[c].spacing);
        cell = cell_with(cases[c].control_set, cases[c].search_space,
                         cases[c].index, frame, 1022);
        quiet();
        /* In the second of the frames it may be in, past the count's top. */
        plant(&sent, cases[c].control_set, 402, cases[c].slot, cases[c].symbol,
              &cases[c].at, frame + 2 * FRAME + cases[c].slot * slot_pairs,
              middle_of(&cell));
        count = look_for(&cell);
        check_int("every time in each of four frames", count,
                  4 * cases[c].looks);
        for (k = 0; k < count; k++) {
            check_true("in order, and none twice",
                       !k || looks[k].at > looks[k - 1].at ||
                           (looks[k].at == looks[k - 1].at &&
                            looks[k].symbol > looks[k - 1].symbol));
            if (!looks[k].read)
                continue;
            read++;
            check_int("frame", looks[k].frame_number, 0);
            check_int("slot", looks[k].slot, cases[c].slot);
            check_int("symbol", looks[k].symbol, cases[c].symbol);
            check_int("place", (int)looks[k].at,
                      (int)(frame + 2 * FRAME + cases[c].slot * slot_pairs));
            check_int("elements", looks[k].candidate.elements,
                      cases[c].at.elements);
            check_true("every field",
                       !memcmp(&looks[k].assignment, &sent, sizeof(sent)));
            check_msg(looks[k].fit > 0.9f, "fit %.2f\n", looks[k].fit);
        }
        check_int("read once", read, 1);
    }
    plant_at(30);
}

/* Noise over samples `from` to `to`, at `times` the level of what is there. */
static void drown(long from, long to, double times) {
    unsigned int state = 1;
    double power = 0.0, half;
    long n;

    for (n = from; n < to; n++)
        power += air_i[n] * air_i[n] + air_q[n] * air_q[n];
    /* Evenly between -half and half, whose square is a third of its mean. */
    half = times * sqrt(1.5 * power / (double)(to - from));
    for (n = from; n < to; n++) {
        state = state * 1103515245u + 12345u;
        air_i[n] += (float)(half * ((state >> 16 & 0x7fff) / 16384.0 - 1.0));
        state = state * 1103515245u + 12345u;
        air_q[n] += (float)(half * ((state >> 16 & 0x7fff) / 16384.0 - 1.0));
    }
}

/* Something else on one of a message's symbols and not on the rest, 20 dB over
   it: what the others say is enough. Either symbol, since the reader may not
   trust the first more than the second. */
static void test_a_symbol_drowned(void) {
    static const struct nr_control_candidate at = { 8, 0 };
    struct nr_assignment sent = { 0, 6, 0, 0, 0, 0, 0, 0 };
    const long frame = 100000;
    int l;

    plant_at(15);
    for (l = 0; l < 2; l++) {
        struct nr_cell cell = cell_with(2, 2, 3, frame, 912);
        long slot = frame + 5 * slot_pairs, from = slot + symbol_at(l);
        int count, k, read = 0;

        quiet();
        plant(&sent, 2, 402, 5, 0, &at, slot, middle_of(&cell));
        drown(from - prefix, from + symbol, 10.0);
        count = look_for(&cell);
        for (k = 0; k < count; k++) {
            if (!looks[k].read)
                continue;
            read++;
            check_int("where it was sent", looks[k].slot, 5);
            check_true("as it was", !memcmp(&looks[k].assignment, &sent,
                                            sizeof(sent)));
        }
        check_msg(read == 1, "with symbol %d drowned, %d read\n", l, read);
    }
    plant_at(30);
}

/* SIB1 itself, with the cell's carrier starting afresh at every symbol as 5G
   has it, for a receiver tuned to `centre_hz`. Every pair of blocks of the
   control resource set is sent with a phase of its own, as it may be. */
static void plant_shared(const struct nr_shared *s, int control_set, int pci,
                         int slot, long at, double middle_hz, double centre_hz,
                         const uint8_t *message) {
    static float soft[NR_SHARED_SOFT_MAX];
    struct nr_control_set set;
    int l, k, n, bit = 0, next = 0, from = 12 * s->first_block, middle;

    nr_control_set_from(spacing, control_set, &set);
    middle = 6 * set.blocks;
    nr_shared_encode(s, pci, message, soft);
    for (l = s->first_symbol; l < s->first_symbol + s->symbols; l++) {
        float re[SYMBOL_MAX] = { 0 }, im[SYMBOL_MAX] = { 0 };
        long start = at + symbol_at(l);
        double begins = -2.0 * M_PI * fmod(centre_hz / NR_WIDE_RATE_HZ *
                                           (double)symbol_at(l), 1.0);

        if (next < s->dmrs_count && s->dmrs[next] == l) {
            float p_re[6 * NR_CONTROL_BLOCKS_MAX];
            float p_im[6 * NR_CONTROL_BLOCKS_MAX];

            nr_shared_dmrs(s, pci, slot, l, p_re, p_im);
            for (k = 0; k < 6 * s->blocks; k++) {
                int bin = (from + 2 * k - middle + symbol) % symbol;

                re[bin] = p_re[k];
                im[bin] = p_im[k];
            }
            next++;
        } else {
            for (k = 0; k < 12 * s->blocks; k++) {
                int bin = (from + k - middle + symbol) % symbol;

                re[bin] = soft[bit++] * 0.70711f;
                im[bin] = soft[bit++] * 0.70711f;
            }
        }
        for (k = from; k < from + 12 * s->blocks; k++) {
            int bin = (k - middle + symbol) % symbol;
            /* Nearly opposite, so two pairs taken for one cancel. */
            double phase = 3.0 * (k / 24);
            float c = (float)cos(phase), t = (float)sin(phase);
            float was = re[bin];

            re[bin] = was * c - im[bin] * t;
            im[bin] = was * t + im[bin] * c;
        }
        lte_fft(re, im, symbol, 1);
        for (n = -prefix; n < symbol; n++) {
            double turn = begins + 2.0 * M_PI * middle_hz * n /
                                       NR_WIDE_RATE_HZ;
            float c = (float)cos(turn), t = (float)sin(turn);
            int m = (n + symbol) % symbol;

            air_i[start + n] += re[m] * c - im[m] * t;
            air_q[start + n] += re[m] * t + im[m] * c;
        }
    }
    check_int("every bit has a place", bit, s->soft_bits);
}

static void test_planted_sib1(void) {
    /* A time, and the symbol of the first reference signal. */
    static const struct { int spacing, control_set, time, dmrs; } cases[] = {
        { 30, 12, 0, 2 }, { 30, 12, 0, 3 }, { 30, 12, 1, 2 }, { 30, 12, 3, 2 },
        { 30, 12, 4, 3 }, { 30, 12, 11, 2 }, { 30, 12, 13, 2 },
        { 30, 12, 13, 3 }, { 15, 7, 0, 2 }, { 15, 7, 0, 3 }, { 15, 6, 1, 3 },
        { 15, 7, 4, 2 }, { 15, 14, 11, 2 }
    };
    static uint8_t message[NR_SHARED_BITS_MAX];
    static struct nr_sib1_block block;
    const long frame = 100000;
    size_t c;
    int k;

    for (k = 0; k < NR_SHARED_BITS_MAX; k++)
        message[k] = k * k / 7 & 1;
    for (c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        struct nr_control_look look = { 0 };
        struct nr_shared shared;
        struct nr_cell cell;

        plant_at(cases[c].spacing);
        cell = cell_with(cases[c].control_set, 5, 0, frame, 40);
        cell.mib.first_dmrs_symbol = cases[c].dmrs;
        look.at = (size_t)(frame + 5 * FRAME / 10);
        look.slot = spacing / 3;
        look.read = 1;
        look.assignment.first_block = 7;
        look.assignment.blocks = 41;
        look.assignment.time_allocation = cases[c].time;
        look.assignment.modulation_coding = 2;
        check_int("covered", nr_shared_from(&look.assignment, cases[c].dmrs,
                                            &shared), 0);
        quiet();
        plant_shared(&shared, cases[c].control_set, cell.pci, look.slot,
                     (long)look.at, middle_of(&cell), 3620.9999e6, message);
        check_int("reads", nr_sib1_read(air_i, air_q, PAIRS, 3620.9999e6,
                                        &cell, &look, NULL, &block), 1);
        check_int("as long", block.count, shared.bits);
        check_true("as it was", !memcmp(block.bits, message,
                                        (size_t)shared.bits));
        check_msg(fabsf(block.turn) < 0.01f, "turned %.3f a symbol\n",
                  block.turn);
        look.assignment.other_information = 1;
        check_int("another message", nr_sib1_read(air_i, air_q, PAIRS,
                                                  3620.9999e6, &cell, &look,
                                                  NULL, &block), -1);
    }
    plant_at(30);
}

/* What samples `from` to `to` hold. */
static double energy(long from, long to) {
    double sum = 0.0;

    for (; from < to; from++)
        sum += (double)air_i[from] * air_i[from] +
               (double)air_q[from] * air_q[from];
    return sum;
}

/* Two cells of one frequency that send in one slot and on the same blocks, the
   second `level` times as strong: its message is found once the first's is
   taken out. */
static void test_a_cell_under_another(void) {
    static const struct { int spacing, control_set; double level; } cases[] = {
        { 15, 2, 0.25 }, { 30, 12, 0.25 }
    };
    static const struct nr_control_candidate at = { 8, 0 };
    static uint8_t messages[2][NR_SHARED_BITS_MAX];
    const double centre = 760.95e6;
    const long frame = 100000;
    size_t c;
    long n;
    int k;

    for (k = 0; k < NR_SHARED_BITS_MAX; k++) {
        messages[0][k] = k * k / 7 & 1;
        messages[1][k] = k * k / 5 & 1;
    }
    for (c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        struct nr_assignment sent = { 0, 6, 0, 0, 0, 0, 0, 0 };
        struct nr_control_look first = { 0 }, second = { 0 };
        static struct nr_sib1_block block;
        struct nr_cell cells[2];
        struct nr_shared shared;
        int slot = 5 * cases[c].spacing / 15;
        double before;
        long place;

        plant_at(cases[c].spacing);
        place = frame + slot * slot_pairs;
        nr_shared_from(&sent, 2, &shared);
        quiet();
        /* The weaker one first, and then all there is turned down. */
        for (k = 1; k >= 0; k--) {
            cells[k] = cell_with(cases[c].control_set, 4, 0, frame, 912);
            cells[k].pci = k ? 146 : 144;
            cells[k].mib.first_dmrs_symbol = 2;
            plant(&sent, cases[c].control_set, cells[k].pci, slot, 0, &at,
                  place, middle_of(&cells[k]));
            plant_shared(&shared, cases[c].control_set, cells[k].pci, slot,
                         place, middle_of(&cells[k]), centre, messages[k]);
            for (n = place; k && n < place + slot_pairs; n++) {
                air_i[n] *= (float)cases[c].level;
                air_q[n] *= (float)cases[c].level;
            }
        }
        for (k = look_for(&cells[1]) - 1; k >= 0; k--)
            check_int("the weaker one is not read", looks[k].read, 0);
        for (k = look_for(&cells[0]) - 1; k >= 0; k--)
            if (looks[k].read)
                first = looks[k];
        check_int("the stronger one is", first.read, 1);
        check_int("and its SIB1", nr_sib1_read(air_i, air_q, PAIRS, centre,
                                               &cells[0], &first, NULL,
                                               &block), 1);
        check_int("which is taken out", nr_sib1_remove(air_i, air_q, PAIRS,
                                                       &cells[0], &first,
                                                       &block), 0);
        for (k = look_for(&cells[1]) - 1; k >= 0; k--)
            if (looks[k].read)
                second = looks[k];
        check_int("then the weaker one is read", second.read, 1);
        check_true("as it was sent", !memcmp(&second.assignment, &sent,
                                             sizeof(sent)));
        check_int("and its SIB1", nr_sib1_read(air_i, air_q, PAIRS, centre,
                                               &cells[1], &second, NULL,
                                               &block), 1);
        check_true("which is its own", !memcmp(block.bits, messages[1],
                                               (size_t)shared.bits));

        /* And one alone leaves next to nothing. */
        quiet();
        plant(&sent, cases[c].control_set, 144, slot, 0, &at, place,
              middle_of(&cells[0]));
        plant_shared(&shared, cases[c].control_set, 144, slot, place,
                     middle_of(&cells[0]), centre, messages[0]);
        before = energy(place, place + slot_pairs);
        nr_sib1_read(air_i, air_q, PAIRS, centre, &cells[0], &first, NULL,
                     &block);
        nr_sib1_remove(air_i, air_q, PAIRS, &cells[0], &first, &block);
        check_msg(energy(0, PAIRS) < 1e-3 * before,
                  "%.4f of it is left\n", energy(0, PAIRS) / before);
        first.read = 0;
        check_int("nothing read, nothing taken out",
                  nr_sib1_remove(air_i, air_q, PAIRS, &cells[0], &first,
                                 &block), -1);
    }
    plant_at(30);
}

/* This search space runs from slot 14 on into the frame after. */
static void test_a_slot_past_the_frame(void) {
    struct nr_cell cell = cell_with(12, 6, 5, 100000, 40);

    quiet();
    check_int("nine times in each of four frames", look_for(&cell), 36);
    check_int("the last slot", looks[5].slot, 19);
    check_int("of the frame", looks[5].frame_number, 40);
    check_int("then the first", looks[6].slot, 0);
    check_int("of the next", looks[6].frame_number, 41);
    check_int("half a millisecond on",
              (int)(looks[6].at - looks[5].at), (int)slot_pairs);
}

/* A block sent in odd frames, and a control channel in even ones. */
static void test_a_block_in_odd_frames(void) {
    struct nr_cell cell = cell_with(12, 5, 0, 100000, 41);
    int count, k;

    quiet();
    count = look_for(&cell);
    check_true("looks", count >= 30);
    for (k = 0; k < count; k++) {
        long even = (long)looks[k].at - looks[k].slot * slot_pairs;

        check_int("in even frames", looks[k].frame_number % 2, 0);
        check_int("where they are", (int)(even - (100000 - FRAME)),
                  (int)((looks[k].frame_number - 40) * FRAME));
    }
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

/* The operator and the band only: the rest names a mast, and this repository is
   public. What read is then taken out, for the weaker cells after it. */
static void check_whose(const struct nr_cell *cell,
                        const struct nr_control_look *look, double centre_hz,
                        const char *network, int band) {
    static struct nr_sib1_block block;
    struct nr_sib1_message m;

    check_int("SIB1 reads", nr_sib1_read(air_i, air_q, PAIRS, centre_hz,
                                         cell, look, NULL, &block), 1);
    check_int("and is one", nr_sib1_parse(block.bits, block.count, &m), 1);
    check_int("of one operator", m.plmn_count, 1);
    check_str("country", m.plmn[0].mcc, "268");
    check_str("network", m.plmn[0].mnc, network);
    check_int("in the band it was heard in, or none", m.band, band);
    nr_sib1_remove(air_i, air_q, PAIRS, cell, look, &block);
}

/* What a cell's strongest message says, and the SIB1 it points to. A `band`
   of 0 is a SIB1 that names none. */
struct said {
    int pci, frame, slot, symbol, first_block, blocks, time, coding;
    const char *network;
    int band;
};

/* 80 ms with the message of some cells in it. The frames, the slots and the
   parity are the network's own, and nothing here is shared with it. The
   strongest of each cell is held to what it said; weaker ones, sent in other
   directions, only to being the same kind of message in a frame it is due.
   `due` is the frame of the slot's first symbol and of a later one, and
   `others` how many messages are not SIB1. */
static void recording(const char *path, int band_number, uint32_t centre_hz,
                      const struct said *said, int said_count,
                      const int due[2], int others) {
    const struct nr_band *band = nr_band_for_number(band_number);
    size_t narrow = nr_scan_look_pairs(band->spacing_khz);
    double references[NR_SCAN_PER_TUNING];
    struct nr_cell cells[8];
    struct capture_sidecar about;
    struct device_profile device;
    float *ni, *nq, *magnitude;
    uint8_t *raw;
    FILE *file = fopen(path, "rb");
    size_t bytes = PAIRS * 4, got;
    int count, found, c, other = 0;

    if (!file) {
        check_skip(path);
        return;
    }
    raw = malloc(bytes);
    ni = malloc(narrow * sizeof(*ni));
    nq = malloc(narrow * sizeof(*nq));
    magnitude = malloc(PAIRS * sizeof(*magnitude));
    check_int("its sidecar", capture_sidecar_read(path, &about), 0);
    device = device_profile_capture(path, about.format, about.full_scale,
                                    NR_WIDE_RATE_HZ, centre_hz);
    got = fread(raw, 1, bytes, file);
    fclose(file);
    check_size("80 ms", got, bytes);
    sdr_dsp_convert_iq(&device, raw, got, air_i, air_q, magnitude, PAIRS);
    lte_decimate(air_i, air_q, PAIRS, (int)(PAIRS / narrow), ni, nq, narrow);
    count = nr_scan_references(band, centre_hz, references);
    found = nr_cell_search(ni, nq, narrow, band->spacing_khz, references,
                           count, cells, 8, NULL);
    for (c = 0; c < said_count; c++) {
        int n, k, read = 0, taken = 0;

        for (n = 0; n < found && cells[n].pci != said[c].pci; n++)
            ;
        check_msg(n < found, "cell %d is not there\n", said[c].pci);
        if (n == found)
            continue;
        nr_broadcast_read(ni, nq, narrow, &cells[n]);
        taken = look_for(&cells[n]);
        for (k = 0; k < taken; k++) {
            const struct nr_assignment *g = &looks[k].assignment;

            if (!looks[k].read)
                continue;
            check_int("nothing in the spare bits", g->reserved, 0);
            check_int("in a frame it is due", looks[k].frame_number,
                      due[looks[k].symbol > 0]);
            if (g->other_information) {
                other++;
                continue;
            }
            check_int("how many blocks", g->blocks, said[c].blocks);
            check_int("when", g->time_allocation, said[c].time);
            if (looks[k].slot == said[c].slot &&
                looks[k].symbol == said[c].symbol) {
                read++;
                check_int("in its frame", looks[k].frame_number,
                          said[c].frame);
                check_int("first block", g->first_block, said[c].first_block);
                check_whose(&cells[n], &looks[k], centre_hz,
                            said[c].network, said[c].band);
            }
            check_int("how coded", g->modulation_coding, said[c].coding);
        }
        check_int("the strongest is read", read, 1);
    }
    check_int("messages that are not SIB1", other, others);
    free(raw);
    free(ni);
    free(nq);
    free(magnitude);
}

static void test_on_air(void) {
    static const struct said at_30[] = {
        { 190, 432, 10, 0, 0, 30, 0, 1, "03", 78 },
        { 191, 434, 12, 1, 12, 30, 0, 1, "03", 78 },
        { 402, 434, 10, 1, 0, 42, 1, 1, "03", 78 },
    };
    static const struct said at_15[] = {
        { 190, 640, 2, 0, 16, 29, 0, 1, "03", 28 },
        { 191, 640, 2, 0, 3, 29, 0, 1, "03", 28 },
    };
    /* The second of its message's two symbols is under something 90 times as
       strong, and 146's is under 144's as well. */
    static const struct said drowned[] = {
        { 144, 912, 5, 0, 0, 6, 0, 0, "06", 0 },
        { 146, 912, 5, 0, 0, 6, 0, 0, "06", 0 },
    };

    static const int due_at_30[2] = { 432, 434 }, due_at_15[2] = { 640, 640 };
    static const int due_drowned[2] = { 912, 912 };

    recording("testfiles/nr_n78_control.bin", 78, 3619000000u, at_30, 3,
              due_at_30, 0);
    recording("testfiles/nr_n28_control.bin", 28, 783750000u, at_15, 2,
              due_at_15, 2);
    recording("testfiles/nr_n28_loud_symbol.bin", 28, 760950000u, drowned, 2,
              due_drowned, 0);
}

int main(void) {
    air_i = malloc(PAIRS * sizeof(*air_i));
    air_q = malloc(PAIRS * sizeof(*air_q));
    if (!air_i || !air_q)
        return 1;
    test_a_planted_message();
    test_a_symbol_drowned();
    test_planted_sib1();
    test_a_cell_under_another();
    test_a_slot_past_the_frame();
    test_a_block_in_odd_frames();
    test_what_it_will_not_look_for();
    test_on_air();
    free(air_i);
    free(air_q);
    return check_report("5G's SIB1 and where it is, planted and on air");
}
