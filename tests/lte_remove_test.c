/*
 * check-lte-remove -- a cell taken out of a block, and what was under it.
 *
 * Over recordings, because what this has to be right about is how a cell
 * arrives: a cell made by the reader's own tables would come out whole however
 * wrong they were.
 */

#include "check.h"

#include "core/sdr_dsp.h"
#include "tech/lte_remove.h"
#include "tech/lte_session.h"

#include <string.h>

#define PAIRS LTE_REMAINDER_PAIRS
#define RATE LTE_SAMPLE_RATE_HZ
#define FULL_SCALE 127.5f

static uint8_t raw[2 * PAIRS];
static float I[PAIRS], Q[PAIRS], M[PAIRS];
static struct lte_remainder under;

static int next_block(FILE *f, const char *path) {
    struct device_profile profile =
        device_profile_capture(path, SAMPLE_FORMAT_U8, FULL_SCALE, 0.0,
                               1920000);

    if (fread(raw, 1, sizeof(raw), f) != sizeof(raw))
        return 0;
    sdr_dsp_convert_iq(&profile, raw, sizeof(raw), I, Q, M, PAIRS);
    return 1;
}

struct counts {
    int blocks;
    int read[504];
    int unread_beside;      /* found only under another, and not read */
};

static int count_reads(const char *path, int look_under, struct counts *out) {
    struct lte_cell_read cells[LTE_CELLS_READ_MAX], plain[LTE_CELLS_READ_MAX];
    FILE *f = fopen(path, "rb");
    int count, before, i, k;

    memset(out, 0, sizeof(*out));
    if (!f) {
        check_skip(path);
        return 0;
    }
    while (next_block(f, path)) {
        out->blocks++;
        count = lte_cells_read(I, Q, PAIRS, RATE, FULL_SCALE,
                               look_under ? &under : NULL, cells);
        before = look_under ? lte_cells_read(I, Q, PAIRS, RATE, FULL_SCALE,
                                             NULL, plain)
                            : count;
        for (i = 0; i < count; i++) {
            out->read[cells[i].cell.pci] += cells[i].read;
            out->unread_beside += i >= before && !cells[i].read;
            for (k = 0; k < i; k++)
                check_true("no identity twice",
                           cells[k].cell.pci != cells[i].cell.pci);
        }
    }
    fclose(f);
    return 1;
}

/* PCI 59 and 158 at 2640 MHz, one primary sequence at one instant. */
static void test_the_weaker_of_two(void) {
    const char *path = "testfiles/lte_b7_two_cells.bin";
    struct counts plain, both;
    int pci, others = 0;

    if (!count_reads(path, 0, &plain) || !count_reads(path, 1, &both))
        return;
    check_int("twenty-two blocks", both.blocks, 22);
    check_true("the search alone misses 158 in a third or more", plain.read[158] < 15);
    check_int("under 59 it reads in every one", both.read[158], 22);
    check_int("and 59 still does", both.read[59], 22);
    for (pci = 0; pci < 504; pci++)
        others += pci != 59 && pci != 158 ? both.read[pci] : 0;
    check_int("nobody else is made up", others, 0);
    check_int("nor listed without having read", both.unread_beside, 0);
}

/* A cell on its own leaves nothing that reads. */
static void test_one_cell_stays_one(const char *path, int pci, int blocks) {
    struct counts plain, both;
    int i, others = 0;

    if (!count_reads(path, 0, &plain) || !count_reads(path, 1, &both))
        return;
    check_int("whole blocks", both.blocks, blocks);
    check_int("read in every one", both.read[pci], blocks);
    for (i = 0; i < 504; i++)
        others += i != pci ? both.read[i] : 0;
    check_int("and nothing under it", others, 0);
}

/* What is taken out is neither found nor read, but for a stray block: a cell
   20 dB over the noise leaves some of itself behind, and one block of thirty
   still read. Two antenna ports in one recording and four in the other. */
static void test_a_removed_cell_is_gone(const char *path, int pci) {
    struct lte_cell_read cells[LTE_CELLS_READ_MAX];
    struct lte_cell left[LTE_MAX_CELLS_PER_CARRIER];
    struct lte_mib mib;
    FILE *f = fopen(path, "rb");
    int count, i, removed = 0, found = 0, read = 0;

    if (!f) {
        check_skip(path);
        return;
    }
    while (next_block(f, path)) {
        count = lte_cells_read(I, Q, PAIRS, RATE, FULL_SCALE, NULL, cells);
        for (i = 0; i < count && cells[i].cell.pci != pci; i++)
            ;
        if (i == count || !cells[i].read)
            continue;
        check_int("taken out", lte_cell_remove(I, Q, PAIRS, RATE,
                                               &cells[i].cell, &cells[i].mib),
                  0);
        removed++;
        read += lte_broadcast_read(I, Q, PAIRS, RATE, &cells[i].cell, &mib,
                                   NULL, NULL);
        count = lte_cell_search_all(I, Q, PAIRS, RATE, FULL_SCALE, left,
                                    LTE_MAX_CELLS_PER_CARRIER, NULL);
        for (i = 0; i < count; i++)
            found += left[i].pci == pci;
    }
    fclose(f);
    check_true("there was one to take out", removed > 0);
    check_true("it does not read any more", read * 10 <= removed);
    check_true("and is not found", found * 10 <= removed);
}

static void test_refusals(void) {
    struct lte_cell cell = { .detected = 1, .pci = 59, .n_id_1 = 19,
                             .n_id_2 = 2 };
    struct lte_mib mib = { .bandwidth_prb = 100, .phich_resource_sixths = 6,
                           .antenna_ports = 2 };
    size_t n;
    int changed = 0;

    memset(I, 0, sizeof(I));
    memset(Q, 0, sizeof(Q));
    check_int("another sample rate",
              lte_cell_remove(I, Q, PAIRS, 2e6, &cell, &mib), -1);
    cell.extended_cp = 1;
    check_int("an extended prefix",
              lte_cell_remove(I, Q, PAIRS, RATE, &cell, &mib), -1);
    cell.extended_cp = 0;
    cell.subframe0_start = 19000;
    check_int("silence", lte_cell_remove(I, Q, PAIRS, RATE, &cell, &mib), 0);
    for (n = 0; n < PAIRS; n++)
        changed += I[n] != 0.0f || Q[n] != 0.0f;
    check_int("stays silent", changed, 0);
}

int main(void) {
    test_the_weaker_of_two();
    test_one_cell_stays_one("testfiles/lte_b20_pci28.bin", 28, 30);
    test_one_cell_stays_one("testfiles/lte_b8_pci330_4port.bin", 330, 12);
    test_a_removed_cell_is_gone("testfiles/lte_b20_pci28.bin", 28);
    test_a_removed_cell_is_gone("testfiles/lte_b8_pci330_4port.bin", 330);
    test_refusals();
    return check_report("an LTE cell taken out, and the one under it");
}
