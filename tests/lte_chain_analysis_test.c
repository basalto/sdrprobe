/*
 * check-lte-chain-analysis -- the public LTE chain walk, over both committed
 * captures, with no window, no receiver and no process launch.
 *
 * `.scratch/deepening/issues/14-*`. The module exists because two diagnostics
 * implemented the same walk and drifted apart twice; this suite is the thing
 * neither of them had. Its job is to pin the facts an adapter may format and
 * the invariants a reorganisation must not quietly move, and to say which is
 * which -- because most of the numbers below are allowed to change with the
 * air and a few are not allowed to change at all.
 *
 * **Both captures, deliberately.** One real cell identity establishes nothing
 * about a walk that is supposed to work on any carrier: `lte_b20_pci28.bin`
 * is a two-port cell under the normal cyclic prefix and
 * `lte_b8_pci330_4port.bin` is a four-port one, which is the same argument
 * that gives the GSM set three captures for three BCCs.
 *
 * **The block size is this suite's own** -- 131072 pairs, the program's
 * `SAMPLE_BLOCK_PAIRS` -- and the figures here are per block of that size.
 * `probe-lte-chain` reads 262144 and its numbers are its own; nothing here
 * may be compared with a live run or with the probe.
 */

#include "check.h"
#include "lte_blank.h"

#include "tech/lte_chain_analysis.h"
#include "core/sdr_dsp.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* 131072 pairs at 1.92 MS/s is 68.3 ms, not the house 65.5. */
#define BLOCK_BYTES (16 * 16384)
#define BLOCK_PAIRS (BLOCK_BYTES / 2)
#define RATE 1920000.0
#define FULL_SCALE 127.5f

static uint8_t raw[BLOCK_BYTES];
static float I[BLOCK_PAIRS], Q[BLOCK_PAIRS], M[BLOCK_PAIRS];

struct walk {
    struct lte_chain_run run;
    int blocks_read;            /* whole blocks pulled from the file */
    int analysed;               /* lte_chain_analyse returned 1 */
    int refused;                /* returned 0 */
    int primary_pci;            /* the last primary seen */
    int primary_changes;
    int normal_cp_blocks;
    int max_ports;
    int neighbours_total;
    int most_at_once;
    /* The invariant: whenever the single-cell search finds a cell, the
       multi-cell list this module used must contain it. */
    int single_found;
    int single_missing_from_all;
    /* Whether the primary was ever not the strongest correlation on the
       carrier, which would mean the choice had changed. */
    int primary_not_strongest;
    /* The port count the broadcast message itself carries, which is the
       CRC-masked truth, as against the coherence estimate above. */
    int mib_ports;
    int mib_prb;
    int combining_used;
    int blocks_330, read_330;
};

/* Whether the walk is told where its blocks sit. */
static int placed;
/* Whether some blocks lose their primary sequence first. */
static int blanking;

static int walk_capture(const char *path, struct walk *out) {
    struct device_profile profile =
        device_profile_capture(path, SAMPLE_FORMAT_U8, FULL_SCALE, 0.0,
                               1920000);
    FILE *f = fopen(path, "rb");

    memset(out, 0, sizeof(*out));
    lte_chain_run_reset(&out->run);
    out->primary_pci = -1;
    if (!f) {
        check_skip(path);
        return 0;
    }
    for (;;) {
        struct lte_chain_result r;
        struct lte_chain_block block = { 0 };
        struct lte_cell single;
        size_t got = fread(raw, 1, sizeof(raw), f);
        int verdict;

        if (got < sizeof(raw))
            break;  /* whole blocks only, so a run is repeatable */
        block.i_samples = I;
        block.q_samples = Q;
        block.pair_count = sdr_dsp_convert_iq(&profile, raw, got, I, Q, M,
                                              BLOCK_PAIRS);
        block.sample_rate_hz = RATE;
        block.full_scale = FULL_SCALE;
        block.place.known = placed;
        block.place.first_pair = (uint64_t)out->blocks_read * BLOCK_PAIRS;
        if (blanking && lte_blank_this(out->blocks_read))
            lte_blank_primary(I, Q, block.pair_count);
        out->blocks_read++;

        verdict = lte_chain_analyse(&out->run, &block, &r);
        if (verdict < 0)
            continue;
        if (verdict == 0) {
            out->refused++;
            continue;
        }
        out->analysed++;

        if (r.primary.pci != out->primary_pci) {
            out->primary_changes++;
            out->primary_pci = r.primary.pci;
        }
        if (r.primary.pci == 330) {
            out->blocks_330++;
            out->read_330 += r.have_mib;
        }
        if (!r.primary.extended_cp)
            out->normal_cp_blocks++;
        if (r.measured.ports_valid && r.measured.port_count > out->max_ports)
            out->max_ports = r.measured.port_count;
        if (r.have_mib) {
            out->mib_ports = r.mib.antenna_ports;
            out->mib_prb = r.mib.bandwidth_prb;
            out->combining_used = r.mib_ports_combined;
        }
        out->neighbours_total += r.neighbour_count;
        if (r.cell_count > out->most_at_once)
            out->most_at_once = r.cell_count;

        /* The primary must have the strongest correlations among the cells
           the search returned -- not the strongest power, which is the wrong
           one to walk. */
        {
            int c;
            for (c = 0; c < r.cell_count; c++)
                if (r.on_carrier[c].pss_correlation *
                        r.on_carrier[c].sss_correlation >
                    r.primary.pss_correlation * r.primary.sss_correlation +
                        1e-6f)
                    out->primary_not_strongest++;
        }

        /* And the invariant this ticket's own history turns on. */
        memset(&single, 0, sizeof(single));
        if (lte_cell_search(I, Q, block.pair_count, RATE, &single, NULL) == 1) {
            int c, present = 0;
            out->single_found++;
            for (c = 0; c < r.cell_count; c++)
                if (r.on_carrier[c].pci == single.pci)
                    present = 1;
            if (!present)
                out->single_missing_from_all++;
        }
    }
    fclose(f);
    return 1;
}

/*
 * Band 20, physical cell identity 28, two ports, normal cyclic prefix.
 *
 * The identity is the check a conjugated primary sequence cannot pass, and it
 * is asserted here at this interface as well as in `check-lte-session`,
 * because the question is different: there it is "the session latches the
 * right cell", here it is "the walk chooses the right primary out of
 * everything on the carrier".
 */
static void test_band_20_reads_cell_28(void) {
    struct walk w;

    if (!walk_capture("testfiles/lte_b20_pci28.bin", &w))
        return;
    check_int("thirty whole blocks", w.blocks_read, 30);
    /* 29 until 2026-12-29, from the search looking at one half-frame. The
       same number as `check-lte-session` pins, through different code. */
    check_int("every one holds a cell", w.analysed, 30);
    check_int("none refused", w.refused, 0);
    check_int("the primary is 28", w.primary_pci, 28);
    check_int("and never changed", w.primary_changes, 1);
    check_int("under the normal cyclic prefix throughout",
              w.normal_cp_blocks, w.analysed);

    /*
     * The port count the **message** carries, which is the CRC-masked answer
     * and the one to assert. `lte_port_coherence()` corroborates it from the
     * reference phases and shares no code with it, but it is a per-block
     * estimate and wobbles -- it reads 3 in at least one block here where the
     * message says 2 throughout. Asserting the estimate would be pinning
     * noise; asserting the message is pinning the decode.
     */
    check_int("the broadcast says two antenna ports", w.mib_ports, 2);
    check_int("over fifty resource blocks", w.mib_prb, 50);
    check_int("read under one-port combining", w.combining_used, 1);
    check_true("and the coherence estimate is in the same neighbourhood",
               w.max_ports >= 2 && w.max_ports <= 4);

    /*
     * Decoded and agreed are two facts. Agreement is adjacent-message
     * equality, so the first decode has nothing to agree with and the
     * relation is exact when every analysed block decodes: 30 and 29.
     * Collapsing them into one number is what this ticket's history did once
     * already, with "messages" meaning both.
     */
    check_int("every block with a cell decoded", (int)w.run.decoded, 30);
    check_int("and all but the first agreed", (int)w.run.agreed, 29);
    check_true("agreement can never exceed decodes",
               w.run.agreed <= w.run.decoded);
}

/*
 * Band 8, physical cell identity 330, four ports. The second capture is the
 * point: a walk fitted to one identity or one port count passes the test
 * above and fails here.
 */
static void test_band_8_reads_cell_330_on_four_ports(void) {
    struct walk w;

    if (!walk_capture("testfiles/lte_b8_pci330_4port.bin", &w))
        return;
    check_int("twelve whole blocks", w.blocks_read, 12);
    check_int("every one holds a cell", w.analysed, 12);
    check_int("none refused", w.refused, 0);
    check_int("the primary is 330", w.primary_pci, 330);
    check_int("and never changed", w.primary_changes, 1);

    /*
     * Four ports and twenty-five resource blocks, read under **four-port**
     * combining where band 20 needed one -- so the walk tries all three
     * hypotheses in order and takes the one that fits, rather than having a
     * favourite. A module fitted to the first capture reads nothing here.
     */
    check_int("the broadcast says four antenna ports", w.mib_ports, 4);
    check_int("over twenty-five resource blocks", w.mib_prb, 25);
    check_int("read under four-port combining", w.combining_used, 4);
    check_int("and the coherence estimate agrees for once", w.max_ports, 4);

    check_int("every block decoded", (int)w.run.decoded, 12);
    check_int("and all but the first agreed", (int)w.run.agreed, 11);
}

/*
 * The same carrier once its neighbours had caught up with it.
 *
 * Cells 330, 394 and 395 share a frame boundary, so their broadcast channels
 * land on the same elements. The first copy in a block reads for cell 330 in
 * one block of these sixteen at most; the block holds six or seven, and added
 * up they read in all but one. The program tried only the first.
 */
static void test_a_crowded_carrier_reads_by_adding_copies(void) {
    struct walk w;

    if (!walk_capture("testfiles/lte_b8_three_cells.bin", &w))
        return;
    check_int("sixteen whole blocks", w.blocks_read, 16);
    check_int("cell 330 is named in every one", w.blocks_330, 16);
    check_true("and read in all but one", w.read_330 >= 15);
    check_int("nobody else's message is read", (int)w.run.decoded, w.read_330);
    check_int("four antenna ports", w.mib_ports, 4);
    check_int("twenty-five resource blocks", w.mib_prb, 25);
    check_int("under four-port combining", w.combining_used, 4);
}

static int looks_at(const struct walk *w, int pci, int *decodes) {
    int i;

    *decodes = 0;
    for (i = 0; i < w->run.tally.count; i++)
        if (w->run.tally.cell[i].pci == pci) {
            *decodes = w->run.tally.cell[i].decodes;
            return w->run.tally.cell[i].looks;
        }
    return 0;
}

/*
 * Two cells with one primary sequence, sent at the same instant. One identity
 * was kept for each root, and it had to beat its runner-up: 59 was named in 12
 * blocks of these 22, and 158 in none.
 */
static void test_two_cells_under_one_peak(void) {
    struct walk w;
    int looks, read;

    if (!walk_capture("testfiles/lte_b7_two_cells.bin", &w))
        return;
    check_int("twenty-two whole blocks", w.blocks_read, 22);
    check_int("a cell in every one", w.refused, 0);
    looks = looks_at(&w, 59, &read);
    check_int("59 is named in all", looks, 22);
    check_int("and read in all", read, 22);
    looks = looks_at(&w, 158, &read);
    check_true("158 beside it in ten or more", looks >= 10);
    check_true("and read in eight or more", read >= 8);
}

/*
 * The LTE view and this walk measure one cell alike.
 *
 * 59 and 158 send their references on the same elements, so the plain power is
 * that of both. The view allowed for it and this walk did not.
 */
static void test_it_measures_as_the_view_does(void) {
    static struct lte_remainder room;
    static struct lte_session session;
    static struct lte_chain_run run;
    const char *path = "testfiles/lte_b7_two_cells.bin";
    struct device_profile profile =
        device_profile_capture(path, SAMPLE_FORMAT_U8, FULL_SCALE, 0.0,
                               1920000);
    FILE *f = fopen(path, "rb");
    float worst = 0.0f, allowed = 0.0f;
    int compared = 0, block_at = 0;

    if (!f) {
        check_skip(path);
        return;
    }
    lte_session_reset(&session);
    lte_chain_run_reset(&run);
    for (; fread(raw, 1, sizeof(raw), f) == sizeof(raw); block_at++) {
        struct lte_chain_result r;
        struct lte_chain_block block = { I, Q, 0, RATE, FULL_SCALE,
                                         { 1, 0, 2640000000u } };
        struct lte_reference_power both;

        block.pair_count = sdr_dsp_convert_iq(&profile, raw, sizeof(raw), I, Q,
                                              M, BLOCK_PAIRS);
        block.place.first_pair = (uint64_t)block_at * BLOCK_PAIRS;
        lte_session_feed(&session, I, Q, block.pair_count, RATE, FULL_SCALE,
                         &block.place, block_at * BLOCK_PAIRS / RATE, &room,
                         NULL, NULL);
        if (lte_chain_analyse(&run, &block, &r) != 1 ||
            r.primary.pci != session.cell.pci ||
            session.carrier_count < 2 || !lte_hold_believes(&run.hold, 158) ||
            !lte_hold_believes(&run.hold, 59))
            continue;
        compared++;
        worst = fmaxf(worst, fabsf(r.measured.power.rsrp_dbfs -
                                   session.measured.power.rsrp_dbfs));
        lte_reference_power(I, Q, block.pair_count, RATE, FULL_SCALE,
                            &r.primary, &both);
        allowed = fmaxf(allowed, both.rsrp_dbfs - r.measured.power.rsrp_dbfs);
    }
    fclose(f);
    check_msg(compared >= 10, "both know both cells in %d blocks", compared);
    check_msg(worst < 0.1f, "the two levels are at most %.2f dB apart",
              (double)worst);
    check_msg(allowed > 1.0f, "and up to %.1f dB under the power of both",
              (double)allowed);
}

/* And found in the blocks where the search names nobody. */
static void test_a_known_cell_is_found_again(void) {
    struct walk alone, held;
    int looks, read;

    blanking = 1;
    if (walk_capture("testfiles/lte_b20_pci28.bin", &alone)) {
        check_int("the search misses four blocks", alone.refused, 4);
        placed = 1;
        walk_capture("testfiles/lte_b20_pci28.bin", &held);
        placed = 0;
        check_int("and none is lost", held.refused, 0);
        check_int("all four from the hold", (int)held.run.held, 4);
        looks = looks_at(&held, 28, &read);
        check_int("28 in every block", looks, 30);
        check_int("read in every one", read, 30);
        check_int("still one search a block", (int)held.run.searches,
                  held.blocks_read);
    }
    blanking = 0;
}

/*
 * **Whatever the single-cell search finds, the multi-cell walk finds too.**
 *
 * This is not a tidy property, it is the fault that shipped. The
 * antenna-port coherence gate belongs on the *neighbours* and was applied to
 * the cell the carrier is about as well, so `lte_cell_search_all` came back
 * empty on a block where `lte_cell_search` returns cell 330 -- two co-channel
 * cells depress each other's reference coherence under the threshold and both
 * were dropped. The multi-cell search must never return less than the path it
 * generalises.
 */
static void test_the_multi_cell_walk_never_loses_a_cell(void) {
    struct walk b20, b8;

    if (!walk_capture("testfiles/lte_b20_pci28.bin", &b20) ||
        !walk_capture("testfiles/lte_b8_pci330_4port.bin", &b8))
        return;

    check_true("the single-cell search finds something on band 20",
               b20.single_found > 0);
    check_int("and the walk never lost it", b20.single_missing_from_all, 0);
    check_true("the single-cell search finds something on band 8",
               b8.single_found > 0);
    check_int("and the walk never lost it", b8.single_missing_from_all, 0);
}

/* The primary is chosen by correlation, never by reference power. A run's
   statistics reset when the identity changes, so a primary that flips block to
   block empties them -- 146 blocks reset to 3, measured. */
static void test_the_primary_is_the_strongest_correlation(void) {
    struct walk w;

    if (!walk_capture("testfiles/lte_b20_pci28.bin", &w))
        return;
    check_int("no block chose a weaker correlation", w.primary_not_strongest,
              0);
    check_int("so the identity never flipped", w.primary_changes, 1);
    check_true("and the statistics kept every sample",
               w.run.stats.pss.count == (unsigned)w.analysed);
    check_int("under one identity", w.run.stats.pci, 28);
}

/* Looks, decodes and verdicts are three facts and not one. An identity seen
   as often as a real cell and never decoding is `unread`, which is the case a
   sightings threshold gets wrong. */
static void test_the_verdicts_stay_distinct(void) {
    struct walk w;
    int i, confirmed = 0, unread = 0, spurious = 0, primary_confirmed = 0;

    if (!walk_capture("testfiles/lte_b20_pci28.bin", &w))
        return;
    for (i = 0; i < w.run.tally.count; i++) {
        const struct lte_cell_sighting *s = &w.run.tally.cell[i];
        enum lte_cell_verdict v = lte_cell_verdict_for(s);

        if (v == LTE_CELL_CONFIRMED) {
            confirmed++;
            if (s->pci == 28)
                primary_confirmed = 1;
        } else if (v == LTE_CELL_UNREAD) {
            unread++;
        } else if (v == LTE_CELL_SPURIOUS) {
            spurious++;
        }
        check_true("no identity decoded more often than it was looked at",
                   s->decodes <= s->looks);
    }
    check_int("cell 28 is confirmed", primary_confirmed, 1);
    check_int("and every identity has a verdict",
              confirmed + unread + spurious, w.run.tally.count);
    check_int("the tally covers the whole carrier, not just the primary",
              w.run.tally.count, 2);
    check_true("so a neighbour was seen and judged", confirmed + unread +
                                                         spurious >
                                                     1);
}

/*
 * One multi-cell search per block.
 *
 * The counter is inside the module because equal answers prove nothing about
 * duplicated work: the live path searched twice for a while -- eleven
 * milliseconds of a sixty-eight millisecond block spent finding the same peaks
 * again -- and every printed figure was identical throughout. This says the
 * module does not search twice; it says nothing about what `lte_dsp.c` does
 * inside one call, which is that module's own business.
 */
static void test_one_search_per_block(void) {
    struct walk w;

    if (!walk_capture("testfiles/lte_b20_pci28.bin", &w))
        return;
    check_true("blocks were analysed", w.run.blocks > 0);
    check_true("one search each", w.run.searches == w.run.blocks);
    check_true("and a block that was refused still counts as one",
               w.run.blocks == (unsigned long)(w.analysed + w.refused));
}

/*
 * The control-flow cases a real capture cannot force, and only those: noise
 * holds no cell, and a short block cannot be looked at.
 *
 * Noise is used here to exercise a *refusal path*, never to establish a radio
 * convention -- a synthetic signal agrees with whatever assumption built it,
 * and every identity above comes from a real capture.
 */
static unsigned rng_state = 12345u;

static float rng_noise(void) {
    rng_state = rng_state * 1103515245u + 12345u;
    return (float)((rng_state >> 16) & 0xffff) / 32768.0f - 1.0f;
}

static void test_the_refusals(void) {
    static float ni[BLOCK_PAIRS], nq[BLOCK_PAIRS];
    struct lte_chain_run run;
    struct lte_chain_result r;
    struct lte_chain_block block = { 0 };
    size_t k;

    for (k = 0; k < BLOCK_PAIRS; k++) {
        ni[k] = rng_noise() * 20.0f;
        nq[k] = rng_noise() * 20.0f;
    }
    lte_chain_run_reset(&run);
    block.i_samples = ni;
    block.q_samples = nq;
    block.pair_count = BLOCK_PAIRS;
    block.sample_rate_hz = RATE;
    block.full_scale = FULL_SCALE;

    check_int("noise holds no cell", lte_chain_analyse(&run, &block, &r), 0);
    check_int("which is a refusal, not an absence of measurement", r.refused,
              1);
    check_int("and no cell to report", r.have_cell, 0);
    check_int("the block still counted", (int)run.blocks, 1);
    check_int("and was still searched once", (int)run.searches, 1);
    check_int("but no cell was tallied", (int)run.cells, 0);

    /* A block too short to look at counts as nothing at all, which is what
       makes a rate over blocks mean anything. */
    block.pair_count = LTE_CHAIN_MIN_PAIRS - 1;
    check_int("a short block cannot be analysed",
              lte_chain_analyse(&run, &block, &r), -1);
    check_int("and does not count", (int)run.blocks, 1);

    block.pair_count = BLOCK_PAIRS;
    block.i_samples = NULL;
    check_int("nor can one with no samples",
              lte_chain_analyse(&run, &block, &r), -1);
    check_int("still one block", (int)run.blocks, 1);
    check_int("a null run is refused", lte_chain_analyse(NULL, &block, &r),
              -1);
}

int main(void) {
    test_a_crowded_carrier_reads_by_adding_copies();
    test_two_cells_under_one_peak();
    test_it_measures_as_the_view_does();
    test_a_known_cell_is_found_again();
    test_band_20_reads_cell_28();
    test_band_8_reads_cell_330_on_four_ports();
    test_the_multi_cell_walk_never_loses_a_cell();
    test_the_primary_is_the_strongest_correlation();
    test_the_verdicts_stay_distinct();
    test_one_search_per_block();
    test_the_refusals();
    return check_report("one LTE chain walk, live or captured");
}
