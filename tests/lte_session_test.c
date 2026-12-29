/*
 * check-lte-session -- an LTE decode replayed block by block, with no window,
 * no receiver and no process launch.
 *
 * `.scratch/deepening/issues/02-decode-sessions.md`, third and largest. The
 * thing most worth having reachable here is the **rule that decides when a
 * broadcast message is believed**: thirty-six parity attempts a block makes a
 * lucky pass expected rather than rare, so a message counts only when a second
 * one agrees about what a cell does not change between frames.
 *
 * `lte_b20_pci28.bin` is at **1.92 MS/s**, not the house rate, and must keep
 * reading cell 28 under the normal cyclic prefix in every block -- that
 * identity is the check a conjugated primary sequence cannot pass.
 */

#include "check.h"

#include "tech/lte_session.h"
#include "core/sdr_dsp.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 131072 pairs at 1.92 MS/s is 68.3 ms, not the house 65.5. */
#define BLOCK_BYTES (16 * 16384)
#define BLOCK_PAIRS (BLOCK_BYTES / 2)
#define RATE 1920000.0
#define FULL_SCALE 127.5f

static uint8_t raw[BLOCK_BYTES];
static float I[BLOCK_PAIRS], Q[BLOCK_PAIRS], M[BLOCK_PAIRS];
static struct lte_session session;

/* What the session is told of where each block sits. */
enum placing {
    UNPLACED,           /* nothing: every block starts from nothing */
    PLACED,
    PLACED_GAPS,        /* two blocks in three never reach it, and are counted */
    PLACED_WRONG        /* 4001 samples further out at every block */
};
static enum placing placing;

struct replay {
    int blocks_fed;
    int held;
    int named_330, named_398;
    int cells_found;
    int parity_passes;
    int messages;
    int off_grid;
    int pci_changes;
    int last_pci;
};

static int replay(const char *path, double rate, struct replay *out) {
    struct device_profile profile =
        device_profile_capture(path, SAMPLE_FORMAT_U8, FULL_SCALE, 0.0,
                               1920000);
    FILE *f = fopen(path, "rb");

    uint64_t block = 0;

    memset(out, 0, sizeof(*out));
    out->last_pci = -1;
    lte_session_reset(&session);
    if (!f) {
        check_skip(path);
        return 0;
    }
    for (;; block++) {
        struct lte_session_event event;
        struct lte_place place = { 1, 0, 927500000 };
        size_t got = fread(raw, 1, sizeof(raw), f);
        size_t pairs;

        if (got < sizeof(raw))
            break;  /* whole blocks only, so a run is repeatable */
        if (placing == PLACED_GAPS && block > 3 && block % 3)
            continue;
        place.first_pair = block * BLOCK_PAIRS +
                           (placing == PLACED_WRONG ? block * 4001 : 0);
        pairs = sdr_dsp_convert_iq(&profile, raw, got, I, Q, M, BLOCK_PAIRS);
        out->blocks_fed++;
        lte_session_feed(&session, I, Q, pairs, rate, FULL_SCALE,
                         placing == UNPLACED ? NULL : &place,
                         (double)out->blocks_fed, NULL, &event);
        if (event.off_grid)
            out->off_grid++;
        if (event.cell_found) {
            out->cells_found++;
            out->held += event.cell_held;
            out->named_330 += session.cell.pci == 330;
            out->named_398 += session.cell.pci == 398;
            if (session.cell.pci != out->last_pci) {
                out->pci_changes++;
                out->last_pci = session.cell.pci;
            }
        }
        if (event.parity_passed)
            out->parity_passes++;
        if (event.message_confirmed)
            out->messages++;
    }
    fclose(f);
    return 1;
}

/* The identity, which is what a conjugated primary sequence cannot produce. */
static void test_cell_28(void) {
    struct replay r;

    if (!replay("testfiles/lte_b20_pci28.bin", RATE, &r)) {
        return;
    }
    check_int("thirty whole blocks", r.blocks_fed, 30);
    /*
     * Twenty-nine of them find the cell, not thirty, and CLAUDE.md's "in
     * every block" overstates it. **Block 25 reads a primary sequence at 0.80
     * and no secondary one at all** -- SSS 0.000, which is the "PSS without
     * SSS" case the LTE notes name as its own diagnosis. It is pre-existing:
     * calling `lte_cell_search()` directly on that block does the same, with
     * no session involved.
     *
     * Pinned exactly rather than loosened to "most blocks", because a change
     * either way is worth noticing -- 30 would mean something improved and 28
     * that something regressed.
     */
    check_int("twenty-nine of them find the cell", r.cells_found, 29);
    check_int("cell 28", session.cell.pci, 28);
    check_int("N_ID_1 9", session.cell.n_id_1, 9);
    check_int("N_ID_2 1", session.cell.n_id_2, 1);
    check_int("normal cyclic prefix", session.cell.extended_cp, 0);
    check_int("and it never changes identity", r.pci_changes, 1);

    check_true("its broadcast decoded", session.mib_valid != 0);
    check_int("two antenna ports", session.mib.antenna_ports, 2);
    check_int("50 resource blocks", session.mib.bandwidth_prb, 50);

    /* The port coherence is a second, independent count of the antennas: it
       reads the reference phases and shares no code with the parity mask. */
    check_true("the ports were measured", session.port_coherence_valid != 0);
}

/*
 * The rule this module exists for. Every message that is believed had a
 * parity pass; not every parity pass becomes a message.
 */
static void test_a_message_needs_a_second_that_agrees(void) {
    struct replay r;

    if (!replay("testfiles/lte_b20_pci28.bin", RATE, &r))
        return;
    check_true("parity passed", r.parity_passes > 0);
    check_true("and messages were believed", r.messages > 0);
    check_msg(r.messages < r.parity_passes,
              "%d messages from %d parity passes: the repeat must cost "
              "something\n", r.messages, r.parity_passes);
    check_int("the first pass is never a message on its own",
              r.messages, r.parity_passes - 1);
    check_int("and the counters agree with the events",
              (int)session.mibs_confirmed, r.messages);
    check_int("as do the decoded ones",
              (int)session.mibs_decoded, r.parity_passes);
}

/*
 * ADR-0014: the arithmetic is the 1.92 MS/s grid and nothing else will do. A
 * run at the house 2 MS/s must say so rather than quietly finding nothing.
 */
static void test_off_the_grid_says_so(void) {
    struct replay r;

    if (!replay("testfiles/lte_b20_pci28.bin", 2000000.0, &r))
        return;
    check_int("every block is off grid", r.off_grid, r.blocks_fed);
    check_int("and no cell is claimed", r.cells_found, 0);
    check_true("the reason names the grid",
               strstr(session.status, "1.920") != NULL);
    check_int("and nothing was latched", session.cell_valid, 0);
}

/* The view's half of `check-lte-chain-analysis`'s crowded carrier: cell 330
   under two neighbours on its own frame boundary, read by adding up copies. */
static void test_a_crowded_carrier(void) {
    struct replay r;

    if (!replay("testfiles/lte_b8_three_cells.bin", RATE, &r))
        return;
    check_msg(r.parity_passes >= 3, "%d of %d blocks read a broadcast\n",
              r.parity_passes, r.blocks_fed);
    check_true("and one is believed", session.mib_valid != 0);
    check_int("four antenna ports", session.mib.antenna_ports, 4);
    check_int("25 resource blocks", session.mib.bandwidth_prb, 25);
}

/*
 * A cell once believed is found where it has to be, in blocks where the search
 * names another or nobody (.scratch/lte-operator-attribution/issues/03).
 */
static void test_a_cell_is_held_between_blocks(void) {
    struct replay alone, held;

    /* Block 25's secondary sequence is there: over one half-frame it is not
       told apart and over thirteen it is. */
    placing = PLACED;
    if (replay("testfiles/lte_b20_pci28.bin", RATE, &held)) {
        check_int("all thirty blocks", held.cells_found, 30);
        check_int("one of them from the hold", held.held, 1);
        check_int("and nobody but cell 28", held.pci_changes, 1);
        check_int("every one read", held.parity_passes, 30);
    }
    placing = UNPLACED;
    if (!replay("testfiles/lte_b8_three_cells.bin", RATE, &alone))
        return;
    placing = PLACED;
    replay("testfiles/lte_b8_three_cells.bin", RATE, &held);
    check_int("nothing is held of a stream with no places", alone.held, 0);
    check_msg(held.named_330 >= 2 * alone.named_330,
              "330 named in %d blocks held against %d\n", held.named_330,
              alone.named_330);
    check_msg(held.parity_passes >= 2 * alone.parity_passes,
              "%d broadcasts read against %d\n", held.parity_passes,
              alone.parity_passes);
    check_int("what is held is 330", session.hold.count, 1);
    check_int("and nobody else", session.hold.cells[0].cell.pci, 330);
    /* 398 passes the measurement in every block and has never read. */
    check_msg(alone.named_398 > held.named_398,
              "398 named %d times held against %d\n", held.named_398,
              alone.named_398);
    placing = UNPLACED;
}

/* Blocks the program was too slow for are counted by the worker, so the ones
   that arrive are still where they are said to be. */
static void test_a_hold_survives_dropped_blocks(void) {
    struct replay gaps;

    placing = PLACED_GAPS;
    if (replay("testfiles/lte_b8_three_cells.bin", RATE, &gaps)) {
        check_true("blocks were dropped", gaps.blocks_fed < 10);
        check_true("a cell is still held", gaps.held > 0);
    }
    placing = UNPLACED;
}

/* Nothing comes from memory alone. */
static void test_a_wrong_place_holds_nothing(void) {
    struct replay wrong;

    placing = PLACED_WRONG;
    if (replay("testfiles/lte_b8_three_cells.bin", RATE, &wrong)) {
        check_int("330 is believed all the same",
                  lte_hold_believes(&session.hold, 330), 1);
        check_int("and never found where it is not", wrong.held, 0);
    }
    placing = UNPLACED;
}

/* The rules around the measurement, with the block loaded once. */
static void test_when_a_cell_is_held(void) {
    struct device_profile profile =
        device_profile_capture("", SAMPLE_FORMAT_U8, FULL_SCALE, 0.0, 1920000);
    FILE *f = fopen("testfiles/lte_b20_pci28.bin", "rb");
    static struct lte_hold hold;
    struct lte_place place = { 1, 1000000, 796000000 };
    struct lte_place later = place;
    struct lte_hold_block block = { I, Q, BLOCK_PAIRS, RATE, place };
    struct lte_cell cell, out;
    struct lte_mib mib;
    int i;

    if (!f) {
        check_skip("testfiles/lte_b20_pci28.bin");
        return;
    }
    check_size("a block", fread(raw, 1, sizeof(raw), f), sizeof(raw));
    fclose(f);
    sdr_dsp_convert_iq(&profile, raw, sizeof(raw), I, Q, M, BLOCK_PAIRS);
    check_int("holding cell 28",
              lte_cell_search(I, Q, BLOCK_PAIRS, RATE, &cell, NULL), 1);
    check_int("which reads",
              lte_broadcast_read(I, Q, BLOCK_PAIRS, RATE, &cell, &mib, NULL,
                                 NULL), 1);

#define RECALL(where) \
    (block.place = *(where), \
     lte_hold_recall(&hold, &block, NULL, 0, &out, 1))
    lte_hold_reset(&hold);
    lte_hold_begin(&hold, &place);
    lte_hold_seen(&hold, &place, &cell);
    check_int("a cell nobody has read is not held", RECALL(&place), 0);
    check_int("one message is not believed",
              lte_hold_read(&hold, &place, &cell, &mib), 0);
    for (i = 0; i < 2 * LTE_HOLD_UNREAD_BLOCKS; i++)
        RECALL(&place);
    check_int("but holds the cell for as long as nobody tries it",
              RECALL(&place), 1);
    for (i = 0; i < LTE_HOLD_TRIAL_BLOCKS - 1; i++)
        lte_hold_unread(&hold, 28);
    check_int("and for a few tries that fail", RECALL(&place), 1);
    lte_hold_unread(&hold, 28);
    check_int("and no more", RECALL(&place), 0);
    lte_hold_read(&hold, &place, &cell, &mib);
    check_int("a second is", lte_hold_read(&hold, &place, &cell, &mib), 1);
    check_int("and it is", RECALL(&place), 1);
    check_int("as itself", out.pci, 28);
    /* The quantities the search measures, so that they can be averaged with
       its own. Not to the digit: it takes the best sample of each. */
    check_close("its primary sequence as the search has it",
                out.pss_correlation, cell.pss_correlation, 0.05);
    check_close("and its secondary one", out.sss_correlation,
                cell.sss_correlation, 0.05);
    check_msg(labs((long)out.subframe0_start - (long)cell.subframe0_start) <= 4,
              "found at %zu against the search's %zu\n", out.subframe0_start,
              cell.subframe0_start);
    check_close("at its frequency", out.frequency_offset_hz,
                cell.frequency_offset_hz, 60.0);
    check_int("not when it is already known",
              lte_hold_recall(&hold, &block, &cell, 1, &out, 1), 0);

    /* The same samples again are a whole number of frames later. */
    later.first_pair += 10 * LTE_FRAME_SAMPLES;
    check_int("ten frames on it is there", RECALL(&later), 1);
    later.first_pair += LTE_FRAME_SAMPLES / 3;
    check_int("a third of a frame out it is not", RECALL(&later), 0);
    later.first_pair += (uint64_t)1 << 40;
    check_int("nor past a break in the stream", RECALL(&later), 0);
    check_int("which forgets the timing", hold.cells[0].placed, 0);
    check_int("and not the cell", lte_hold_believes(&hold, 28), 1);
    lte_hold_seen(&hold, &later, &cell);
    check_int("so one sighting brings it back", RECALL(&later), 1);

    for (i = 0; i < LTE_HOLD_UNREAD_BLOCKS - 1; i++)
        lte_hold_unread(&hold, 28);
    check_int("a believed one is given longer", lte_hold_believes(&hold, 28),
              1);
    lte_hold_unread(&hold, 28);
    check_int("and then not believed", lte_hold_believes(&hold, 28), 0);

    lte_hold_read(&hold, &later, &cell, &mib);
    lte_hold_read(&hold, &later, &cell, &mib);
    later.carrier_hz += 2;
    lte_hold_begin(&hold, &later);
    check_int("two hertz is the same carrier", hold.count, 1);
    later.carrier_hz += 100000;
    lte_hold_begin(&hold, &later);
    check_int("the next channel is not", hold.count, 0);
#undef RECALL

    lte_hold_begin(&hold, &place);
    for (i = 0; i < LTE_HOLD_CELLS + 1; i++) {
        cell.pci = 100 + i;
        lte_hold_read(&hold, &place, &cell, &mib);
    }
    check_int("it keeps so many", hold.count, LTE_HOLD_CELLS);
    check_int("dropping the oldest", hold.cells[0].cell.pci, 101);
}

/* A block too short for a half-frame is its own answer. */
static void test_a_short_block(void) {
    struct lte_session_event event;
    static float zero[LTE_HALF_FRAME_SAMPLES];

    lte_session_reset(&session);
    check_int("too few samples",
              lte_session_feed(&session, zero, zero, 1000, RATE, FULL_SCALE,
                               NULL, 0.0, NULL, &event),
              0);
    check_int("and it says which", event.block_too_short, 1);
    check_int("not off grid", event.off_grid, 0);
    check_true("the reason names the shortfall",
               strstr(session.status, "cell search needs") != NULL);

    check_int("a null session",
              lte_session_feed(NULL, zero, zero, 1000, RATE, FULL_SCALE, NULL,
                               0.0, NULL, &event),
              0);
    check_int("null buffers",
              lte_session_feed(&session, NULL, NULL, 1000, RATE, FULL_SCALE,
                               NULL, 0.0, NULL, &event),
              0);
}

/*
 * The statistics reset when the identity changes, which is load-bearing: a
 * carrier here alternates between two cells block to block, and an average
 * across both would sit under a heading naming one of them.
 */
static void test_the_statistics_follow_the_identity(void) {
    struct replay r;

    if (!replay("testfiles/lte_b20_pci28.bin", RATE, &r))
        return;
    check_int("the statistics belong to cell 28", session.stats.pci, 28);
    check_true("and counted every block", session.stats.pss.count > 0);
    check_msg((int)session.stats.pss.count == r.cells_found,
              "pss counted %d of the %d blocks that found a cell\n",
              (int)session.stats.pss.count, r.cells_found);

    /* Handing the statistics a different identity clears them. */
    lte_stats_for_cell(&session.stats, 99);
    check_int("a new identity resets them", (int)session.stats.pss.count, 0);
    check_int("and takes the new one", session.stats.pci, 99);
}

/* Reset forgets the cell and everything measured about it. */
static void test_reset(void) {
    struct replay r;

    if (!replay("testfiles/lte_b20_pci28.bin", RATE, &r))
        return;
    check_true("a cell is known", session.cell_valid != 0);
    lte_session_reset(&session);
    check_int("and then it is not", session.cell_valid, 0);
    check_int("nor its broadcast", session.mib_valid, 0);
    check_int("nor the previous pass it was comparing against",
              session.hold.count, 0);
    check_msg(session.blocks_seen == 0, "the funnel is cleared too\n");
}


/*
 * The agreement rule, on its own.
 *
 * It is one function with two users -- this session and `--lte-chain` -- and
 * it got there by being written twice and then proved identical. The property
 * below is what "identical" meant: **a pass is agreed exactly when it equals
 * the pass before it**, so over any sequence the count is the number of
 * adjacent equal pairs. Both old spellings satisfied it; this pins the rule
 * rather than either spelling.
 */
static void test_the_repeat_rule(void) {
    struct lte_mib_repeat r;
    struct lte_mib a, b;
    int i, mismatches = 0;

    memset(&a, 0, sizeof(a));
    a.bandwidth_prb = 50;
    a.phich_resource_sixths = 1;
    a.antenna_ports = 2;
    b = a;
    b.antenna_ports = 4;   /* a cell does not change this between frames */

    lte_mib_repeat_reset(&r);
    check_int("the first pass agrees with nothing",
              lte_mib_repeat_observe(&r, &a), 0);
    check_int("a repeat of it agrees", lte_mib_repeat_observe(&r, &a), 1);
    check_int("and again", lte_mib_repeat_observe(&r, &a), 1);
    check_int("a different message does not",
              lte_mib_repeat_observe(&r, &b), 0);
    check_int("but its own repeat does", lte_mib_repeat_observe(&r, &b), 1);
    check_int("back to the first, which is not a repeat of the second",
              lte_mib_repeat_observe(&r, &a), 0);

    /* The frame number advances and must not break agreement -- that is what
       lte_mib_same_cell leaves out, and what it is for. */
    {
        struct lte_mib later = a;
        later.system_frame_number = a.system_frame_number + 7;
        lte_mib_repeat_reset(&r);
        lte_mib_repeat_observe(&r, &a);
        check_int("a later frame of the same cell still agrees",
                  lte_mib_repeat_observe(&r, &later), 1);
    }

    /* Reset forgets, so the next pass agrees with nothing. */
    lte_mib_repeat_reset(&r);
    check_int("after a reset, nothing to agree with",
              lte_mib_repeat_observe(&r, &a), 0);

    /*
     * The property, over every sequence of eight passes drawn from three
     * distinct messages: the count equals the number of adjacent equal pairs.
     */
    {
        const struct lte_mib *alphabet[3];
        struct lte_mib c = a;
        long combo;

        c.bandwidth_prb = 6;
        alphabet[0] = &a;
        alphabet[1] = &b;
        alphabet[2] = &c;

        for (combo = 0; combo < 6561; combo++) {   /* 3^8 */
            long v = combo;
            int seq[8], agreed = 0, adjacent = 0;

            for (i = 0; i < 8; i++) { seq[i] = (int)(v % 3); v /= 3; }
            lte_mib_repeat_reset(&r);
            for (i = 0; i < 8; i++)
                agreed += lte_mib_repeat_observe(&r, alphabet[seq[i]]);
            for (i = 1; i < 8; i++)
                adjacent += (seq[i] == seq[i - 1]);
            if (agreed != adjacent)
                mismatches++;
        }
        check_int("over 6561 sequences, agreements are adjacent equal pairs",
                  mismatches, 0);
    }

    check_int("a null rule agrees with nothing",
              lte_mib_repeat_observe(NULL, &a), 0);
    check_int("and a null message too",
              lte_mib_repeat_observe(&r, NULL), 0);
}

int main(void) {
    test_the_repeat_rule();
    test_cell_28();
    test_a_message_needs_a_second_that_agrees();
    test_off_the_grid_says_so();
    test_a_crowded_carrier();
    test_a_cell_is_held_between_blocks();
    test_a_hold_survives_dropped_blocks();
    test_a_wrong_place_holds_nothing();
    test_when_a_cell_is_held();
    test_a_short_block();
    test_the_statistics_follow_the_identity();
    test_reset();
    return check_report("an LTE decode, block by block");
}
