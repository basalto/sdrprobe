#include "check.h"

#include "tech/lte_dsp.h"
#include "tech/lte_gold.h"
#include "tech/lte_sib1.h"
#include "tech/lte_transport.h"
#include "tech/lte_turbo.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/*
 * Subframe 5 written and read back, over the arrangements no recording here
 * has: one real cell sends its message one way, in format 1A, localised, at
 * level 4, on two ports of fifty blocks.
 *
 * The writer places things with the reader's own layout, so this cannot find a
 * misread standard. That is check-lte-control's half, and the real cell's.
 * What it finds is a path that does not work.
 */

static struct lte_sib1_work work;
static uint32_t rng = 7;

static uint32_t next_random(void) {
    rng = rng * 1664525u + 1013904223u;
    return rng >> 8;
}
static double uniform(void) { return (next_random() & 0xffffu) / 65536.0; }
static double normal(void) {
    double a = uniform(), b = uniform();
    return sqrt(-2.0 * log(1.0 - a)) * cos(2.0 * M_PI * b);
}

/* What is sent, port by port, before any channel. */
static float tx_re[4][LTE_SUBFRAME_SYMBOLS][LTE_MAX_SUBCARRIERS];
static float tx_im[4][LTE_SUBFRAME_SYMBOLS][LTE_MAX_SUBCARRIERS];

static void put_bits(const struct lte_control_config *cfg, int symbol,
                     const int *subcarriers, int count, const uint8_t *bits,
                     int *pair) {
    const float r = (float)sqrt(0.5);
    int n;

#define SIGN(b) ((b) ? -r : r)
    if (cfg->ports == 1) {
        for (n = 0; n < count; n++) {
            tx_re[0][symbol][subcarriers[n]] = SIGN(bits[2 * n]);
            tx_im[0][symbol][subcarriers[n]] = SIGN(bits[2 * n + 1]);
        }
        return;
    }
    for (n = 0; n + 1 < count; n += 2, (*pair)++) {
        int a = subcarriers[n], b = subcarriers[n + 1];
        int p = cfg->ports == 4 ? *pair & 1 : 0;
        int q = cfg->ports == 4 ? p + 2 : 1;
        float ar = SIGN(bits[2 * n]), ai = SIGN(bits[2 * n + 1]);
        float br = SIGN(bits[2 * n + 2]), bi = SIGN(bits[2 * n + 3]);
        int port;
        for (port = 0; port < 4; port++)
            tx_re[port][symbol][a] = tx_im[port][symbol][a] =
                tx_re[port][symbol][b] = tx_im[port][symbol][b] = 0.0f;
        tx_re[p][symbol][a] = ar;
        tx_im[p][symbol][a] = ai;
        tx_re[p][symbol][b] = br;
        tx_im[p][symbol][b] = bi;
        tx_re[q][symbol][a] = -br;
        tx_im[q][symbol][a] = bi;
        tx_re[q][symbol][b] = ar;
        tx_im[q][symbol][b] = -ai;
    }
#undef SIGN
}

struct message {
    int quiet;              /* nobody else is being served */
    int whole;              /* a level 8 message keeps its first half */
    enum lte_dci_format format;
    int distributed, gap2, level, candidate, cfi, redundancy, mcs;
    int start, length;
    int addressed;           /* 0 leaves the control message out */
    int spoiled;             /* 1 sends a block whose parity is wrong */
    int again;               /* 1 sends the bits it already holds */
    int bit_count;
    uint8_t bits[LTE_SIB1_MAX_BITS];
};

static void write_number(uint8_t *bits, int *at, int count, int value) {
    while (count--)
        bits[(*at)++] = (uint8_t)((value >> count) & 1);
}
static int width_of(int values) {
    int n = 0;
    while ((1 << n) < values)
        n++;
    return n;
}

/* `slot` is 10 for subframe 5. */
static void write_subframe(const struct lte_control_config *cfg, int slot,
                           struct message *m) {
    static struct lte_reg regs[LTE_MAX_REGS];
    static uint8_t scramble[2 * LTE_SUBFRAME_SYMBOLS * LTE_MAX_SUBCARRIERS];
    static uint8_t coded[2 * LTE_SUBFRAME_SYMBOLS * LTE_MAX_SUBCARRIERS];
    static uint8_t d[3][LTE_TURBO_MAX_K + LTE_TURBO_TAIL];
    uint8_t dci[LTE_DCI_MAX_BITS] = {0}, block[LTE_TURBO_MAX_K];
    int subcarriers[LTE_MAX_SUBCARRIERS], first[4];
    int width = cfg->prb * LTE_SC_PER_PRB;
    int port, l, k, n, i, regs_count, pair, at = 0, count, total;
    struct lte_assignment a;
    struct lte_rm_plan plan;
    unsigned int parity;

    memset(tx_re, 0, sizeof(tx_re));
    memset(tx_im, 0, sizeof(tx_im));
    /* Everybody else's traffic, so that nothing decodes for want of
       interference. */
    for (l = 0; l < LTE_SUBFRAME_SYMBOLS && !m->quiet; l++) {
        uint8_t noise[4];
        pair = 0;
        for (k = 0; k + 1 < width; k += 2) {
            int two[2] = {k, k + 1};
            for (i = 0; i < 4; i++)
                noise[i] = (uint8_t)(next_random() & 1u);
            put_bits(cfg, l, two, 2, noise, &pair);
        }
    }

    /* The format indicator. */
    lte_cfi_codeword(m->cfi, coded);
    lte_gold_sequence((uint32_t)((slot / 2 + 1) * (2 * cfg->pci + 1) * 512 +
                                 cfg->pci), LTE_CFI_BITS, scramble);
    for (n = 0; n < LTE_CFI_BITS; n++)
        coded[n] ^= scramble[n];
    lte_cfi_groups(cfg, first);
    for (n = pair = 0; n < 4; n++) {
        struct lte_reg reg;
        lte_reg_at(cfg, 0, first[n], &reg);
        put_bits(cfg, 0, reg.subcarrier, 4, coded + 8 * n, &pair);
    }

    /* The control message. */
    if (m->format == LTE_DCI_1A) {
        write_number(dci, &at, 1, 1);
        write_number(dci, &at, 1, m->distributed);
        write_number(dci, &at, width_of(cfg->prb * (cfg->prb + 1) / 2),
                     lte_riv_encode(cfg->prb, m->start, m->length));
        write_number(dci, &at, 5, m->mcs);
        write_number(dci, &at, 3, 0);
        write_number(dci, &at, 1, m->gap2);
        write_number(dci, &at, 2, m->redundancy);
        write_number(dci, &at, 2, 1);
    } else {
        int step = cfg->prb < 50 ? 2 : 4, most = lte_vrb_count(cfg->prb, 0);
        if (cfg->prb >= 50)
            write_number(dci, &at, 1, m->gap2);
        write_number(dci, &at, width_of(most / step * (most / step + 1) / 2),
                     lte_riv_encode(lte_vrb_count(cfg->prb, m->gap2) / step,
                                    m->start / step, m->length / step));
        write_number(dci, &at, 5, m->mcs);
    }
    check_true("the assignment is one a cell could send",
               lte_assignment_parse(m->format, dci, cfg->prb, &a));
    regs_count = lte_control_layout(cfg, m->cfi, regs);
    count = m->level * LTE_REGS_PER_CCE;
    at = m->candidate * m->level * LTE_REGS_PER_CCE;
    check_true("the message fits the control region", at + count <= regs_count);
    lte_dci_encode(dci, lte_dci_bits(m->format, cfg->prb), LTE_SI_RNTI, coded,
                   8 * count);
    lte_gold_sequence((uint32_t)(slot / 2 * 512 + cfg->pci), 8 * regs_count,
                      scramble);
    for (n = 0; m->addressed && n < count; n++) {
        for (i = 0; i < 8; i++)
            coded[8 * n + i] ^= scramble[8 * (at + n) + i];
        pair = 0;
        put_bits(cfg, regs[at + n].symbol, regs[at + n].subcarrier, 4,
                 coded + 8 * n, &pair);
        /*
         * A level 8 message opens with a whole level 4 one, the same bits
         * from the same start, and is read as that if it can be. Losing the
         * first half is what makes level 8 necessary.
         */
        if (m->level == 8 && !m->whole && n < count / 2)
            for (port = 0; port < 4; port++)
                for (i = 0; i < 4; i++) {
                    k = regs[at + n].subcarrier[i];
                    tx_re[port][regs[at + n].symbol][k] = 0.0f;
                    tx_im[port][regs[at + n].symbol][k] = 0.0f;
                }
    }

    /* The block itself. */
    m->bit_count = a.transport_bits;
    for (n = 0; n < m->bit_count; n++)
        block[n] = m->bits[n] = m->again ? m->bits[n]
                                         : (uint8_t)(next_random() & 1u);
    parity = lte_crc24a(block, m->bit_count) ^ (m->spoiled ? 0x10u : 0u);
    for (n = 0; n < 24; n++)
        block[m->bit_count + n] = (uint8_t)((parity >> (23 - n)) & 1u);
    lte_turbo_encode(block, m->bit_count + 24, d[0], d[1], d[2]);
    check_int("a whole turbo block",
              lte_rm_plan_make(&plan, m->bit_count + 24, 0), 0);
    for (l = total = 0; l < LTE_SUBFRAME_SYMBOLS; l++)
        total += 2 * lte_data_subcarriers(cfg, slot / 2, m->cfi, &a, l,
                                          subcarriers);
    lte_rate_match(&plan, m->redundancy, d[0], d[1], d[2], coded, total);
    lte_gold_sequence(LTE_SI_RNTI * 16384u + (uint32_t)(slot / 2 * 512 +
                                                        cfg->pci),
                      total, scramble);
    for (n = 0; n < total; n++)
        coded[n] ^= scramble[n];
    for (l = at = pair = 0; m->addressed && l < LTE_SUBFRAME_SYMBOLS; l++) {
        n = lte_data_subcarriers(cfg, slot / 2, m->cfi, &a, l, subcarriers);
        put_bits(cfg, l, subcarriers, n, coded + at, &pair);
        at += 2 * n;
    }

    /* References last, over whatever is there. */
    for (l = 0; l < LTE_SUBFRAME_SYMBOLS; l++)
        for (port = 0; port < cfg->ports; port++) {
            float re[2 * LTE_MAX_PRB], im[2 * LTE_MAX_PRB];
            int from, other;
            n = lte_crs_wide(cfg->pci, cfg->prb, slot + l / 7, l % 7, port,
                             &from, re, im);
            for (i = 0; i < n; i++)
                for (other = 0; other < 4; other++) {
                    tx_re[other][l][from + 6 * i] = other == port ? re[i] : 0;
                    tx_im[other][l][from + 6 * i] = other == port ? im[i] : 0;
                }
        }
}

/* Two paths, the second 6 dB down and up to a microsecond late, and different
   for every port: the kind of channel the real recording has. */
static void channel_at(int port, int k, double *re, double *im) {
    static const double late[4] = {0.6e-6, 1.0e-6, 0.3e-6, 0.8e-6};
    double a = 1.1 * port + 0.4, b = -2.0 * M_PI * k * 15000.0 * late[port] +
                                     2.3 * port;
    *re = cos(a) + 0.5 * cos(b);
    *im = sin(a) + 0.5 * sin(b);
}

static void receive(const struct lte_control_config *cfg, double sigma,
                    float re[][LTE_MAX_SUBCARRIERS],
                    float im[][LTE_MAX_SUBCARRIERS]) {
    int l, k, port;

    for (l = 0; l < LTE_SUBFRAME_SYMBOLS; l++)
        for (k = 0; k < cfg->prb * LTE_SC_PER_PRB; k++) {
            double sr = sigma * normal(), sj = sigma * normal();
            for (port = 0; port < cfg->ports; port++) {
                double hr, hi;
                channel_at(port, k, &hr, &hi);
                sr += hr * tx_re[port][l][k] - hi * tx_im[port][l][k];
                sj += hr * tx_im[port][l][k] + hi * tx_re[port][l][k];
            }
            re[l][k] = (float)sr;
            im[l][k] = (float)sj;
        }
}

static void read_back(const char *label, const struct lte_control_config *cfg,
                      struct message *m) {
    static struct lte_sib1_block out;

    m->addressed = 1;
    write_subframe(cfg, 10, m);
    receive(cfg, 0.1, work.grid_re, work.grid_im);
    memset(&out, 0, sizeof(out));
    check_msg(lte_sib1_from_grid(cfg, 0.0, &work, NULL, &out) == 1 &&
                  out.bit_count == m->bit_count &&
                  !memcmp(out.bits, m->bits, (size_t)m->bit_count),
              "%s: cell %d, %d blocks, %d ports: status %d, cfi %d for %d\n",
              label, cfg->pci, cfg->prb, cfg->ports, (int)out.status, out.cfi,
              m->cfi);
    check_int("the version it was sent in", out.redundancy, m->redundancy);
    check_int("the level it was sent at", out.level, m->level);
}

static void test_every_arrangement(void) {
    static const int widths[6] = {6, 15, 25, 50, 75, 100};
    static const int ports[3] = {1, 2, 4}, pcis[3] = {300, 1, 503};
    int w, p, gap2;

    for (w = 0; w < 6; w++)
        for (p = 0; p < 3; p++) {
            struct lte_control_config cfg = {pcis[p], widths[w], ports[p], 1,
                                             0};
            struct message m = {0};
            /* The narrowest cell has room for one candidate. */
            int wide = widths[w] > 15;

            m.cfi = 3;
            m.level = 4;
            m.mcs = 2;
            m.length = 4;
            m.start = 1;
            read_back("1A localised", &cfg, &m);
            m.redundancy = 2;
            m.distributed = 1;
            m.candidate = wide;
            read_back("1A distributed", &cfg, &m);
            m.format = LTE_DCI_1C;
            m.start = 0;
            m.redundancy = 3;
            m.level = wide ? 8 : 4;
            read_back("1C", &cfg, &m);
            for (gap2 = 1; gap2 < 2 && widths[w] >= 50; gap2++) {
                m.gap2 = 1;
                m.start = 8;
                read_back("1C, second gap", &cfg, &m);
                m.format = LTE_DCI_1A;
                read_back("1A, second gap", &cfg, &m);
            }
        }
}

/* The whole width's reference signals, against the narrow module's, which has
   read real cells: its twelve are the middle twelve of any width. */
static void test_wide_references(void) {
    static const int widths[6] = {6, 15, 25, 50, 75, 100};
    int w, port, slot;

    for (w = 0; w < 6; w++)
        for (slot = 0; slot < 20; slot += 5)
            for (port = 0; port < 4; port++) {
                float nr[12], ni[12], wr[2 * LTE_MAX_PRB], wi[2 * LTE_MAX_PRB];
                int symbol = port < 2 ? 0 : 1, first, m, bad = 0;
                lte_crs_sequence(330, slot, symbol, port, 0, nr, ni);
                check_int("references", lte_crs_wide(330, widths[w], slot,
                                                     symbol, port, &first, wr,
                                                     wi), 2 * widths[w]);
                for (m = 0; m < 12; m++)
                    bad += nr[m] != wr[m + widths[w] - 6] ||
                           ni[m] != wi[m + widths[w] - 6];
                check_int("references unlike the narrow ones", bad, 0);
            }
}

/* ------------------------------------------------------------------ */
/* And from samples.                                                   */
/* ------------------------------------------------------------------ */

#define AIR_PAIRS 131072
static float air_i[AIR_PAIRS], air_q[AIR_PAIRS];

static void add_sync(const struct lte_control_config *cfg, int subframe5) {
    float re[62], im[62], s[62];
    int middle = cfg->prb * 6, n, port;

    lte_pss_sequence(cfg->pci % 3, re, im);
    lte_sss_sequence(cfg->pci / 3, cfg->pci % 3, subframe5, s);
    for (port = 0; port < 4; port++)
        for (n = -36; n < 36; n++)
            tx_re[port][5][middle + n] = tx_im[port][5][middle + n] =
                tx_re[port][6][middle + n] = tx_im[port][6][middle + n] = 0.0f;
    for (n = 0; n < 62; n++) {
        tx_re[0][6][middle - 31 + n] = re[n];
        tx_im[0][6][middle - 31 + n] = im[n];
        tx_re[0][5][middle - 31 + n] = s[n];
    }
}

/* The written subframe as samples from `start`, turning at `offset_hz`. */
static void add_to_air(const struct lte_control_config *cfg, int factor,
                       size_t start, double offset_hz) {
    static float gr[LTE_SUBFRAME_SYMBOLS][LTE_MAX_SUBCARRIERS];
    static float gi[LTE_SUBFRAME_SYMBOLS][LTE_MAX_SUBCARRIERS];
    static double cosine[2048], sine[2048];
    int size = 128 * factor, half = cfg->prb * 6, l, n, k;
    size_t at = start;

    for (n = 0; n < size; n++) {
        cosine[n] = cos(2.0 * M_PI * n / size);
        sine[n] = sin(2.0 * M_PI * n / size);
    }
    receive(cfg, 0.0, gr, gi);
    for (l = 0; l < LTE_SUBFRAME_SYMBOLS; l++) {
        int prefix = (l % 7 ? 9 : 10) * factor;
        for (n = -prefix; n < size; n++, at++) {
            double re = 0.0, im = 0.0, turn;
            for (k = 0; k < 2 * half; k++) {
                int bin = k < half ? k - half : k - half + 1;
                int t = (int)(((long)bin * n % size + size) % size);
                re += gr[l][k] * cosine[t] - gi[l][k] * sine[t];
                im += gr[l][k] * sine[t] + gi[l][k] * cosine[t];
            }
            turn = 2.0 * M_PI * offset_hz * (double)at /
                   (factor * LTE_SAMPLE_RATE_HZ);
            air_i[at] += (float)(re * cos(turn) - im * sin(turn));
            air_q[at] += (float)(re * sin(turn) + im * cos(turn));
        }
    }
}

static void quiet_air(double sigma) {
    size_t n;
    for (n = 0; n < AIR_PAIRS; n++) {
        air_i[n] = (float)(sigma * normal());
        air_q[n] = (float)(sigma * normal());
    }
}

static struct message plain_message(void) {
    struct message m = {0};
    m.cfi = 2;
    m.level = 4;
    m.mcs = 2;
    m.start = 20;
    m.length = 3;
    m.addressed = 1;
    return m;
}

static int find_in_air(size_t count, double rate,
                       const struct lte_control_config *cfg, double offset_hz,
                       struct lte_sib1_block *out) {
    struct lte_sib1_samples in = {air_i, air_q, count, rate, 0.0, 0};
    return lte_sib1_find(&in, cfg, NULL, offset_hz, &work, NULL, out);
}

static void test_from_samples(void) {
    struct lte_control_config cfg = {300, 50, 2, 6, 0};
    struct message m = plain_message();
    static struct lte_sib1_block out;
    const double rate = 8 * LTE_SAMPLE_RATE_HZ;
    /* Two whole subcarriers out and some, as an uncalibrated dongle is. */
    const double offset = 30350.0;
    /* No whole subframe 0 fits either side of this one, which is the case
       lte_cell_search() reports no cell for. */
    const size_t start = 51003;

    write_subframe(&cfg, 10, &m);
    add_sync(&cfg, 1);
    quiet_air(3.0);
    add_to_air(&cfg, 8, start, offset);
    check_int("read from samples",
              find_in_air(AIR_PAIRS, rate, &cfg, offset - 400.0,
                          &out), 1);
    check_true("the same bits", out.bit_count == m.bit_count &&
                                    !memcmp(out.bits, m.bits,
                                            (size_t)m.bit_count));
    check_close("the offset it was sent at", out.frequency_offset_hz, offset,
                30.0);
    check_close("where it was", (double)out.subframe_start, (double)start,
                12.0);
    {
        static float ni[LTE_SIB1_NARROW_MAX], nq[LTE_SIB1_NARROW_MAX];
        struct lte_cell cell;
        size_t n = lte_decimate(air_i, air_q, AIR_PAIRS, 8, ni, nq,
                                LTE_SIB1_NARROW_MAX);
        check_size("decimated", n, AIR_PAIRS / 8);
        check_int("the cell search reports nothing here",
                  lte_cell_search(ni, nq, n, LTE_SAMPLE_RATE_HZ, &cell, NULL),
                  0);
    }

    check_int("another cell's identity reads nothing", 0,
              (cfg.pci = 303,
               find_in_air(AIR_PAIRS, rate, &cfg, offset,
                          &out)));
    cfg.pci = 300;
    check_int("a rate that does not cover the cell",
              find_in_air(AIR_PAIRS, LTE_SAMPLE_RATE_HZ, &cfg, offset,
                          &out), -1);
    check_int("samples too short to hold a subframe",
              find_in_air(15359, rate, &cfg, offset,
                          &out), 0);
    check_int("said so", (int)out.status, LTE_SIB1_NO_SUBFRAME);
}

/*
 * Two cells of 25 blocks on one carrier. The weaker, at `gain` of the other, is
 * in its subframe 5; the stronger is in the subframe of `slot` and `late`
 * samples behind it. It serves nobody else: what it sends them cannot be taken
 * out, and would bury the weaker's control message.
 */
#define PAIR_SAMPLES 32768
static void two_on_air(const struct lte_control_config *weak,
                       struct message *below, float gain,
                       const struct lte_control_config *strong,
                       struct message *above, int slot, int late) {
    const size_t start = 9001;
    size_t n;

    above->quiet = 1;
    quiet_air(1.0);
    write_subframe(weak, 10, below);
    add_sync(weak, 1);
    add_to_air(weak, 4, start, 310.0);
    for (n = 0; n < PAIR_SAMPLES; n++) {
        air_i[n] *= gain;
        air_q[n] *= gain;
    }
    write_subframe(strong, slot, above);
    add_sync(strong, slot == 10);
    add_to_air(strong, 4, start + (size_t)late, 310.0);
}

/* Read one of them, knowing of `other` or of nobody. */
static int read_beside(const struct lte_control_config *cfg,
                       const struct lte_control_config *other,
                       struct lte_sib1_block *out) {
    struct lte_sib1_samples in = {air_i, air_q, PAIR_SAMPLES,
                                  4 * LTE_SAMPLE_RATE_HZ, 0.0, 0};
    struct lte_sib1_others others = {0};

    if (other) {
        others.count = 1;
        others.cell[0] = *other;
    }
    return lte_sib1_find(&in, cfg, &others, 0.0, &work, NULL, out);
}

static int said(const struct lte_sib1_block *out, const struct message *m) {
    return out->bit_count == m->bit_count &&
           !memcmp(out->bits, m->bits, (size_t)m->bit_count);
}

/*
 * PCI 59 and 158 at 2640 MHz: one time, reference signals on the same
 * subcarriers and both messages in the same blocks, one 8 dB under the other.
 * Read alone the weaker says nothing.
 */
static void test_under_a_stronger_cell(void) {
    static const int ports[3] = {1, 2, 4};
    static struct lte_sib1_block out;
    int p;

    for (p = 0; p < 3; p++) {
        struct lte_control_config strong = {59, 25, ports[p], 6, 0};
        struct lte_control_config weak = {158, 25, ports[p], 6, 0};
        struct lte_control_config absent = {62, 25, ports[p], 6, 0};
        struct message below = plain_message(), above = plain_message();

        below.start = above.start = 8;
        two_on_air(&weak, &below, 0.4f, &strong, &above, 10, 0);
        check_int("the weaker does not read alone",
                  read_beside(&weak, NULL, &out), 0);
        check_int("nor beside a cell that is not there",
                  read_beside(&weak, &absent, &out), 0);
        check_msg(read_beside(&weak, &strong, &out) == 1,
                  "%d ports: not read with the stronger known", ports[p]);
        check_true("its own bits", said(&out, &below));
        check_close("the offset", out.frequency_offset_hz, 310.0, 30.0);
        check_int("and the stronger reads whoever is known",
                  read_beside(&strong, &weak, &out), 1);
        check_true("with its own", said(&out, &above));
    }
}

/*
 * A control message sent on eight elements reads from its first four, and the
 * weaker's is under the other four. 20 dB down the stronger's format indicator
 * is in its way as well.
 */
static void test_all_of_the_stronger_goes(void) {
    static const float gains[] = { 0.25f, 0.1f };
    static struct lte_sib1_block out;
    struct lte_control_config strong = {59, 25, 2, 6, 0};
    struct lte_control_config weak = {158, 25, 2, 6, 0};
    size_t n;

    for (n = 0; n < sizeof(gains) / sizeof(gains[0]); n++) {
        struct message below = plain_message(), above = plain_message();

        below.start = above.start = 8;
        below.candidate = 1;
        above.level = 8;
        above.whole = 1;
        two_on_air(&weak, &below, gains[n], &strong, &above, 10, 0);
        check_int("the stronger reads", read_beside(&strong, NULL, &out), 1);
        check_int("from four elements", out.level, 4);
        check_msg(read_beside(&weak, &strong, &out) == 1 && said(&out, &below),
                  "at %.2f of it the weaker does not", gains[n]);
    }
}

/* A stronger cell that keeps another time does not come out, and the weaker is
   then read as if nobody knew of it. */
static void test_a_stronger_cell_at_another_time(void) {
    static const struct { int pci, slot, late; } beside[] = {
        { 59, 0, 0 }, { 60, 0, 0 }, { 60, 10, 66 }
    };
    static struct lte_sib1_block out;
    size_t n;

    for (n = 0; n < sizeof(beside) / sizeof(beside[0]); n++) {
        struct lte_control_config strong = {beside[n].pci, 25, 2, 6, 0};
        struct lte_control_config weak = {158, 25, 2, 6, 0};
        struct message below = plain_message(), above = plain_message();

        below.start = 8;
        above.start = 14;
        two_on_air(&weak, &below, 0.8f, &strong, &above, beside[n].slot,
                   beside[n].late);
        check_msg(read_beside(&weak, NULL, &out) == 1,
                  "case %d: does not read alone", (int)n);
        check_msg(read_beside(&weak, &strong, &out) == 1 && said(&out, &below),
                  "case %d: knowing of the stronger hides it", (int)n);
    }
}

/*
 * How far out the offset given may be. It is one block's measurement, and at
 * 2.6 GHz some were 1.2 to 1.5 kHz out: the turn between slots then wraps, and
 * every later block was read 2 kHz from the cell.
 */
static void test_an_offset_past_the_wrap(void) {
    static const double out_by[] = { -1500.0, -1100.0, 1100.0, 1500.0 };
    struct lte_control_config cfg = {300, 50, 2, 6, 0};
    struct message m = plain_message();
    static struct lte_sib1_block out;
    const double rate = 8 * LTE_SAMPLE_RATE_HZ, offset = 250.0;
    size_t i;

    write_subframe(&cfg, 10, &m);
    add_sync(&cfg, 1);
    quiet_air(3.0);
    add_to_air(&cfg, 8, 51003, offset);
    for (i = 0; i < sizeof(out_by) / sizeof(out_by[0]); i++) {
        check_int("read", find_in_air(AIR_PAIRS, rate, &cfg,
                                      offset + out_by[i], &out), 1);
        check_close("at the cell's own offset", out.frequency_offset_hz,
                    offset, 30.0);
    }
}

/* The three ways of finding nothing are three different answers. */
static void test_what_nothing_means(void) {
    struct lte_control_config cfg = {300, 50, 2, 6, 0};
    struct message m = plain_message();
    static struct lte_sib1_block out;
    const double rate = 8 * LTE_SAMPLE_RATE_HZ;

    write_subframe(&cfg, 0, &m);
    add_sync(&cfg, 0);
    quiet_air(3.0);
    add_to_air(&cfg, 8, 60000, 0.0);
    find_in_air(AIR_PAIRS, rate, &cfg, 0.0,
                          &out);
    check_int("subframe 0 is not subframe 5", (int)out.status,
              LTE_SIB1_NO_SUBFRAME);

    m.addressed = 0;
    write_subframe(&cfg, 10, &m);
    add_sync(&cfg, 1);
    quiet_air(3.0);
    add_to_air(&cfg, 8, 60000, 0.0);
    find_in_air(AIR_PAIRS, rate, &cfg, 0.0,
                          &out);
    check_int("an odd frame carries no message", (int)out.status,
              LTE_SIB1_NO_MESSAGE);

    m.addressed = 1;
    m.spoiled = 1;
    write_subframe(&cfg, 10, &m);
    add_sync(&cfg, 1);
    quiet_air(3.0);
    add_to_air(&cfg, 8, 60000, 0.0);
    check_int("a spoiled block is not read",
              find_in_air(AIR_PAIRS, rate, &cfg, 0.0,
                          &out), 0);
    check_int("and is called that", (int)out.status, LTE_SIB1_BAD_PARITY);
}

/*
 * One message, over and over, too weak to be read from any one copy: a frame
 * every 10 ms, the message in every other one and somebody else's traffic in
 * the rest. Returns the copies it took, or 0 for never.
 */
static struct lte_sib1_combine pile;
#define SIGMA_WEAK 1.6      /* reads at 1.4 to 1.8; at 1.0 one copy does */

static int add_up(const struct lte_control_config *cfg, struct message *m,
                  double sigma, int first_frame, double wrong_seconds,
                  int *alone) {
    static const int order[4] = {0, 2, 3, 1};
    static struct lte_sib1_block out;
    static struct lte_sib1_block one;
    int frame;

    memset(&pile, 0, sizeof(pile));
    m->again = 0;
    for (frame = first_frame; frame < first_frame + 80; frame++) {
        double at = 100.0 + 0.010 * frame + (frame & 2 ? wrong_seconds : 0.0);

        m->addressed = !(frame & 1);
        m->redundancy = order[frame / 2 & 3];
        write_subframe(cfg, 10, m);
        m->again = 1;
        receive(cfg, sigma, work.grid_re, work.grid_im);
        memset(&one, 0, sizeof(one));
        *alone += lte_sib1_from_grid(cfg, 0.0, &work, NULL, &one);
        memset(&out, 0, sizeof(out));
        if (lte_sib1_from_grid(cfg, at, &work, &pile, &out) == 1) {
            check_true("the bits that were sent",
                       out.bit_count == m->bit_count &&
                           !memcmp(out.bits, m->bits, (size_t)m->bit_count));
            check_int("in the version sent last", out.redundancy,
                      m->redundancy);
            return out.copies;
        }
    }
    return 0;
}

static void test_copies_add_up(void) {
    struct lte_control_config cfg = {300, 50, 2, 6, 0};
    int format, first, alone = 0;

    for (format = LTE_DCI_1A; format <= LTE_DCI_1C; format++)
        /* Every version it can start in, from either half of the frames. */
        for (first = 0; first < 8; first++) {
            struct message m = {0};
            int copies;

            m.format = (enum lte_dci_format)format;
            m.cfi = 2;
            m.level = 4;
            m.mcs = format == LTE_DCI_1A ? 8 : 12;
            m.length = 4;
            copies = add_up(&cfg, &m, SIGMA_WEAK, first, 0.0, &alone);
            check_msg(copies > 1, "format %d from frame %d: %d copies\n",
                      format, first, copies);
        }
    check_int("and none of them could be read by itself", alone, 0);
}

/* A subframe that is not a whole number of frames after the last is a false
   detection or has a hole in it, and does not go on the pile. */
static void test_a_copy_off_the_grid(void) {
    struct lte_sib1_combine before;
    struct lte_control_config cfg = {300, 50, 2, 6, 0};
    struct message m = plain_message();
    static struct lte_sib1_block out;
    int n;

    m.spoiled = 1;
    memset(&pile, 0, sizeof(pile));
    for (n = 0; n < 2; n++) {
        write_subframe(&cfg, 10, &m);
        receive(&cfg, 0.1, work.grid_re, work.grid_im);
        lte_sib1_from_grid(&cfg, 5.0 + 0.020 * n, &work, &pile, &out);
    }
    check_int("two on the grid", pile.copies, 2);
    before = pile;
    lte_sib1_from_grid(&cfg, 5.063, &work, &pile, &out);
    check_int("one 3 ms off it is not added", pile.copies, 2);
    check_int("nor counted as a frame", (long)pile.frame, (long)before.frame);
    lte_sib1_from_grid(&cfg, 5.080, &work, &pile, &out);
    check_int("the next one is", pile.copies, 3);
    check_int("in its place", (long)pile.frame, 8);
    for (n = 0; n < 4; n++)
        lte_sib1_from_grid(&cfg, 6.004 + 0.020 * n, &work, &pile,
                                    &out);
    check_int("a grid that has moved starts the pile again", pile.copies, 1);
    /* A looped recording. Ten milliseconds are ten milliseconds across the
       join and the version that comes next is not. */
    lte_sib1_from_grid(&cfg, 4.004, &work, &pile, &out);
    check_int("and so does a clock that went back", pile.copies, 1);
    check_int("from its first frame", (long)pile.frame, 0);
}

/* One parity in 65536 passes by chance, so an assignment can be a false one. */
static void test_a_false_assignment_gives_way(void) {
    struct lte_control_config cfg = {300, 50, 2, 6, 0};
    static struct lte_sib1_block out;
    static const int starts[6] = {4, 20, 20, 4, 20, 20};
    int n;

    memset(&pile, 0, sizeof(pile));
    for (n = 0; n < 6; n++) {
        struct message m = plain_message();
        m.spoiled = 1;
        m.start = starts[n];
        write_subframe(&cfg, 10, &m);
        receive(&cfg, 0.1, work.grid_re, work.grid_im);
        lte_sib1_from_grid(&cfg, 0.020 * n, &work, &pile, &out);
        if (n == 1)
            check_int("the true one replaces a false first",
                      pile.assignment.prb[0][0], 20);
        if (n == 3)
            check_int("and outlasts a false one after it",
                      pile.assignment.prb[0][0], 20);
    }
    check_int("with its copies still there", pile.copies, 5);
}

/*
 * A stronger cell beside the wanted one, on the same channel and a few
 * kilohertz off it. The cyclic prefix belongs to whoever is loudest; on air
 * that put the wanted cell's offset 3.3 kHz out and nothing was read.
 */
#define LOUDER 1.2f
static void test_a_louder_neighbour(void) {
    struct lte_control_config cfg = {300, 50, 2, 6, 0};
    struct lte_control_config other = {304, 50, 2, 6, 0};
    static struct lte_sib1_block out;
    const double rate = 8 * LTE_SAMPLE_RATE_HZ;
    struct message m = plain_message(), theirs = plain_message();
    int n, l, k, port;

    quiet_air(3.0);
    m.level = 4;
    m.mcs = 0;
    for (n = 0; n < 5; n++) {
        write_subframe(&other, 2 * n, &theirs);
        for (port = 0; port < 4; port++)
            for (l = 0; l < LTE_SUBFRAME_SYMBOLS; l++)
                for (k = 0; k < LTE_MAX_SUBCARRIERS; k++) {
                    tx_re[port][l][k] *= LOUDER;
                    tx_im[port][l][k] *= LOUDER;
                }
        add_to_air(&other, 8, 40000 + 15360 * (size_t)n, 4300.0);
    }
    write_subframe(&cfg, 10, &m);
    add_sync(&cfg, 1);
    add_to_air(&cfg, 8, 60000, 1000.0);
    check_int("read beside a louder cell",
              find_in_air(AIR_PAIRS, rate, &cfg, 900.0,
                          &out), 1);
    check_close("at its own offset", out.frequency_offset_hz, 1000.0, 60.0);
}

/* At 30.72 MS/s a block is 4.27 ms, and the cell search needs a subframe that
   comes round every 10. */
static void test_blocks_that_follow_on(void) {
    static struct lte_narrow_run run;
    const double rate = 16 * LTE_SAMPLE_RATE_HZ, block = AIR_PAIRS / rate;
    struct lte_sib1_samples in = {air_i, air_q, AIR_PAIRS, rate, 7.0, 0};

    memset(&run, 0, sizeof(run));
    check_size("one is not enough", lte_narrow_add(&run, &in), 0);
    in.started_at += block;
    check_size("two are", lte_narrow_add(&run, &in), 2 * AIR_PAIRS / 16);
    in.started_at += block;
    check_size("and are used once", lte_narrow_add(&run, &in), 0);
    in.started_at += 2 * block;
    check_size("a block missing starts again", lte_narrow_add(&run, &in), 0);
    in.started_at += block;
    check_size("from there", lte_narrow_add(&run, &in), 2 * AIR_PAIRS / 16);
    in.rate = 8 * LTE_SAMPLE_RATE_HZ;
    check_size("at half the rate one is enough", lte_narrow_add(&run, &in),
               AIR_PAIRS / 8);
}

/* Another message comes in any subframe. Where is known from the eight frames
   SIB1 placed, corrected by the primary sequence when there is one. */
static void test_the_other_messages(void) {
    const struct lte_control_config cfg = {300, 50, 2, 6, 0};
    const double rate = 8 * LTE_SAMPLE_RATE_HZ;
    const size_t length = 8 * LTE_SUBFRAME_SAMPLES, first = 20003;
    const size_t start = first + 2 * length, cut = start + 6000;
    const struct lte_si_clock true_clock = {
        1, 1e6 + (double)first - 25.0 * (double)length, 0 };
    static struct lte_si_found found;
    struct lte_sib1_samples in = {air_i, air_q, AIR_PAIRS, rate, 0.0, 1000000};
    uint8_t wanted[LTE_SI_SUBFRAMES] = { 0 };
    struct lte_si_clock clock = true_clock;
    struct message none = plain_message(), m = plain_message();

    none.addressed = 0;
    quiet_air(3.0);
    write_subframe(&cfg, 10, &none);
    add_sync(&cfg, 1);
    add_to_air(&cfg, 8, first, 1000.0);
    write_subframe(&cfg, 14, &m);           /* subframe 7, no 27 of 80 */
    add_to_air(&cfg, 8, start, 1000.0);

    check_int("nothing wanted, nothing tried",
              lte_si_find(&in, &cfg, NULL, 900.0, &clock, wanted, &work,
                          &found), 0);
    check_int("at all", found.tried, 0);
    wanted[27] = 1;
    clock.began += 40.0;
    check_int("read where it is", lte_si_find(&in, &cfg, NULL, 900.0, &clock,
                                              wanted, &work, &found), 1);
    check_int("alone", found.tried, 1);
    check_true("the same bits",
               found.block[0].bit_count == m.bit_count &&
                   !memcmp(found.block[0].bits, m.bits, (size_t)m.bit_count));
    check_close("and the clock put right", clock.began, true_clock.began, 12.0);

    /* A primary sequence far from where the clock has it is another cell's. */
    clock.began = true_clock.began + 4000.0;
    lte_si_find(&in, &cfg, NULL, 900.0, &clock, wanted, &work, &found);
    check_close("a clock is not moved far", clock.began,
                true_clock.began + 4000.0, 0.0);

    /* Two blocks, and the message begins in one and ends in the other. */
    clock = true_clock;
    in.count = cut;
    check_int("half of it is nothing", lte_si_find(
                  &in, &cfg, NULL, 900.0, &clock, wanted, &work, &found), 0);
    in.i += cut;
    in.q += cut;
    in.first_pair += cut;
    in.count = AIR_PAIRS - cut;
    check_int("and the rest completes it, with no sequence heard", lte_si_find(
                  &in, &cfg, NULL, 900.0, &clock, wanted, &work, &found), 1);
    check_true("the same bits again",
               found.block[0].bit_count == m.bit_count &&
                   !memcmp(found.block[0].bits, m.bits, (size_t)m.bit_count));
    check_int("once", lte_si_find(&in, &cfg, NULL, 900.0, &clock, wanted,
                                  &work, &found), 0);

    clock.set = 0;
    check_int("without a clock there is no telling", lte_si_find(
                  &in, &cfg, NULL, 900.0, &clock, wanted, &work, &found), -1);
}

/* SIB1's version says which of eight frames it was in, and a break in the
   stream says that it no longer does. */
static void test_the_clock(void) {
    static const int turn_of[4] = { 0, 3, 1, 2 };
    const double rate = 8 * LTE_SAMPLE_RATE_HZ, frame = 0.01 * rate;
    struct lte_sib1_samples in = {NULL, NULL, 131072, rate, 0.0, 5000000};
    static struct lte_sib1_block block;
    struct lte_si_clock clock = { 0 };
    uint8_t wanted[LTE_SI_SUBFRAMES] = { 0 };
    int version;

    for (version = 0; version < 4; version++) {
        block.redundancy = version;
        block.subframe_start = 3000;
        check_int("set", lte_si_clock_set(&clock, &in, &block), 1);
        check_close("two frames for every turn", clock.began,
                    5003000.0 - frame * (2 * turn_of[version] + 0.5), 1e-3);
    }
    block.redundancy = 0;
    block.subframe_start = 0;
    lte_si_clock_set(&clock, &in, &block);      /* they begin in subframe 5 */
    wanted[14] = 1;
    check_int("not in these", lte_si_any_wanted(&in, &clock, wanted), 0);
    wanted[13] = 1;
    check_int("the end of these", lte_si_any_wanted(&in, &clock, wanted), 1);
    in.first_pair += (uint64_t)(8.0 * frame) * 7;
    check_int("and of those eight frames on",
              lte_si_any_wanted(&in, &clock, wanted), 1);
    lte_si_clock_follow(&clock, &in);
    check_int("over dropped blocks", clock.set, 1);
    in.first_pair += (uint64_t)1 << 32;
    lte_si_clock_follow(&clock, &in);
    check_int("not over a break", clock.set, 0);
}

static void test_the_rate_for_a_width(void) {
    static const int widths[6] = {6, 15, 25, 50, 75, 100};
    int w;

    for (w = 0; w < 6; w++) {
        int factor = lte_rate_factor(widths[w]);
        int needed = widths[w] * LTE_SC_PER_PRB + 1;
        check_true("the transform holds the cell", 128 * factor >= needed);
        check_true("and half of it would not",
                   factor == 1 || 64 * factor < needed);
    }
    check_int("no such width", lte_rate_factor(20), 0);
    check_int("the narrow rate", lte_rate_multiple(1920000.0), 1);
    check_int("the widest", lte_rate_multiple(30720000.0), 16);
    check_int("three times is not a multiple", lte_rate_multiple(5760000.0), 0);
    check_int("nor is the house rate", lte_rate_multiple(2000000.0), 0);
}

int main(void) {
    test_the_rate_for_a_width();
    test_wide_references();
    test_every_arrangement();
    test_from_samples();
    test_the_other_messages();
    test_the_clock();
    test_under_a_stronger_cell();
    test_all_of_the_stronger_goes();
    test_a_stronger_cell_at_another_time();
    test_what_nothing_means();
    test_copies_add_up();
    test_a_copy_off_the_grid();
    test_a_false_assignment_gives_way();
    test_a_louder_neighbour();
    test_blocks_that_follow_on();
    test_an_offset_past_the_wrap();
    return check_report("LTE SIB1: a subframe 5 to a transport block");
}
