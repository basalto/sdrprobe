/*
 * 5G's SIB1 in a recording, look by look: how each cell says it is sent, and
 * whose cell it says that is.
 *
 *     make probe-nr-sib1 FILE_NR=captures/x.bin FREQ_NR=3619000000
 *
 * The recording is at 30.72 MS/s whichever band it is of, tuned where the
 * second argument says in hertz. Every place where a cell may say it gets a
 * line, read or not, with how much its reference signals look like themselves.
 * A block that does not read alone is added to those of its cell that did not
 * either, and one that reads so says how many went before it. What reads is
 * taken out of the samples, and the cells of which nothing did are gone through
 * again after the rest.
 *
 * The tracking area and the cell identity name a mast, so they are printed
 * only with SHOW_SIB1=identity: this output gets pasted into tickets.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "probe_capture.h"
#include "tech/lte_dsp.h"
#include "tech/nr_scan.h"
#include "tech/nr_sib1.h"
#include "tech/nr_sib1_message.h"

#define LOOKS 80
#define KNOWN 48

/* Returns 1 when it read. */
static int print_sib1(float *i, float *q, size_t pairs, double centre,
                      const struct nr_cell *cell,
                      const struct nr_control_look *look,
                      struct nr_shared_sum *sum, int identity) {
    static struct nr_sib1_block block;
    struct nr_sib1_message m;
    int before = sum->count;
    int result = nr_sib1_read(i, q, pairs, centre, cell, look, sum,
                              &block), n;

    if (result == 1)
        nr_sib1_remove(i, q, pairs, cell, look, &block);
    printf("      sib1 ");
    if (result < 0) {
        printf("not covered\n");
        return 0;
    }
    printf("bits %d fit %.2f ", block.count, (double)block.fit);
    if (!result) {
        printf("no parity\n");
        return 0;
    }
    if (!nr_sib1_parse(block.bits, block.count, &m)) {
        printf("not a message this reads\n");
        return 0;
    }
    if (sum->count > before)
        printf("with %d before it ", before);
    printf("band %d operator", m.band);
    for (n = 0; n < m.plmn_count; n++) {
        printf(" %s-%s", m.plmn[n].mcc, m.plmn[n].mnc);
        if (identity)
            printf(" (area %d identity %llu)", m.plmn[n].tracking_area,
                   (unsigned long long)m.plmn[n].cell_identity);
    }
    printf("\n");
    return 1;
}

int main(int argc, char **argv) {
    static struct nr_cell cells[16];
    static struct nr_known_cell known[KNOWN];
    static struct nr_control_look looks[LOOKS];
    const struct nr_band *band;
    double references[NR_SCAN_PER_TUNING], centre = 0.0;
    struct device_profile device;
    struct nr_shared_sum *sums;
    float *i, *q, *ni, *nq;
    FILE *file;
    size_t narrow, pairs;
    int part, count = 0, known_count = 0, k;

    if (argc < 3 || argc > 4 || (argc == 4 && strcmp(argv[3], "identity")) ||
        !(centre = atof(argv[2]))) {
        fprintf(stderr, "usage: nr_sib1_probe capture.bin centre_hz "
                "[identity]\n");
        return 2;
    }
    for (k = 0; (band = nr_band_at(k)); k++)
        if ((count = nr_scan_references(band, centre, references)))
            break;
    if (!band) {
        fprintf(stderr, "no 5G band here has %.2f MHz\n", centre / 1e6);
        return 2;
    }
    narrow = nr_scan_look_pairs(band->spacing_khz);
    pairs = narrow * (size_t)(NR_WIDE_RATE_HZ / nr_rate_hz(band->spacing_khz));
    file = probe_capture_open(argv[1], NR_WIDE_RATE_HZ, &device);
    i = malloc(pairs * sizeof(*i));
    q = malloc(pairs * sizeof(*q));
    ni = malloc(narrow * sizeof(*ni));
    nq = malloc(narrow * sizeof(*nq));
    sums = calloc(NR_PCI_COUNT, sizeof(*sums));
    if (!file || !i || !q || !ni || !nq || !sums)
        return 1;
    for (part = 0; probe_capture_read(file, &device, i, q, NULL, pairs) ==
                   pairs; part++) {
        int n, turn, found, said[16] = { 0 };

        lte_decimate(i, q, pairs, (int)(pairs / narrow), ni, nq, narrow);
        found = nr_cell_search_all(ni, nq, narrow, band->spacing_khz,
                                   references, count, known, known_count,
                                   cells, 16);
        /* As a scan does, which asks for those on its list by name. */
        for (n = 0; n < found; n++) {
            for (k = 0; k < known_count &&
                        (known[k].pci != cells[n].pci ||
                         known[k].reference_hz != cells[n].reference_hz); k++)
                ;
            if (k == known_count && cells[n].reads && known_count < KNOWN) {
                known[known_count].pci = cells[n].pci;
                known[known_count++].reference_hz = cells[n].reference_hz;
            }
        }
        printf("part %d found %d\n", part, found);
        for (turn = 0; turn < 2 * found; turn++) {
            int taken;

            n = turn % found;
            if (said[n])
                continue;
            taken = nr_control_find(i, q, pairs, &cells[n], looks, LOOKS);
            printf("  cell %d reads %d block %d looks %d\n", cells[n].pci,
                   cells[n].reads, cells[n].mib.block_index, taken);
            for (k = 0; k < taken; k++) {
                const struct nr_control_look *l = &looks[k];
                const struct nr_assignment *g = &l->assignment;

                printf("    frame %d slot %d symbol %d elements %d first %d "
                       "fit %.2f ",
                       l->frame_number, l->slot, l->symbol,
                       l->candidate.elements, l->candidate.first,
                       (double)l->fit);
                if (l->read) {
                    printf("blocks %d+%d time %d interleaved %d mcs %d "
                           "version %d other %d reserved %d\n",
                           g->first_block,
                           g->blocks, g->time_allocation, g->interleaved,
                           g->modulation_coding, g->redundancy_version,
                           g->other_information, g->reserved);
                    said[n] |= print_sib1(i, q, pairs, centre, &cells[n], l,
                                          &sums[cells[n].pci], argc == 4);
                } else {
                    printf("no parity\n");
                }
            }
        }
    }
    fclose(file);
    return 0;
}
