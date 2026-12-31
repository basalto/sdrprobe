/*
 * System Information Block 1 in a whole-cell recording, block by block, at the
 * block the program uses.
 *
 *   make probe-lte-sib1 FILE_SIB1=captures/x.bin RATE_SIB1=15360000
 *
 * The cell and its width come from the recording's own decimated copy, the way
 * a file with no receiver behind it has to be read (ADR-0030). It prints how
 * far each block got and, once, the operator. The tracking area code and cell
 * identity name a mast, so they are printed only when asked for, with
 * SHOW_SIB1=identity: this output gets pasted into tickets.
 */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "probe_capture.h"
#include "runtime/acquisition.h"
#include "tech/lte_dsp.h"
#include "tech/lte_mib.h"
#include "tech/lte_sib1.h"
#include "tech/lte_sib1_message.h"

/* About 68 ms at 1.92 MS/s: what the narrow chain is used to. */
#define NARROW_PAIRS SAMPLE_BLOCK_PAIRS

static struct lte_sib1_work work;
static float si[SAMPLE_BLOCK_PAIRS], sq[SAMPLE_BLOCK_PAIRS];

/* The cell, from the narrow chain over the start of the recording. */
static int identify(FILE *file, const struct device_profile *device,
                    int factor, struct lte_control_config *cfg,
                    double *offset_hz) {
    static const int ports[3] = {1, 2, 4};
    size_t wide = (size_t)NARROW_PAIRS * (size_t)factor, got;
    float *wi = malloc(wide * sizeof(*wi)), *wq = malloc(wide * sizeof(*wq));
    float *ni = malloc(NARROW_PAIRS * sizeof(*ni));
    float *nq = malloc(NARROW_PAIRS * sizeof(*nq));
    struct lte_cell cell;
    int read = 0, p;

    if (!wi || !wq || !ni || !nq) {
        fprintf(stderr, "out of memory\n");
        exit(1);
    }
    got = probe_capture_read(file, device, wi, wq, NULL, wide);
    got = lte_decimate(wi, wq, got, factor, ni, nq, NARROW_PAIRS);
    if (lte_cell_search(ni, nq, got, LTE_SAMPLE_RATE_HZ, &cell, NULL) == 1) {
        size_t at;
        printf("cell found: pss %.2f sss %.2f offset %.0f Hz\n",
               cell.pss_correlation, cell.sss_correlation,
               cell.frequency_offset_hz);
        for (at = cell.subframe0_start;
             !read && at + LTE_SUBFRAME_SAMPLES <= got;
             at += LTE_FRAME_SAMPLES)
            for (p = 0; p < 3 && !read; p++) {
                float soft[LTE_PBCH_SOFT_BITS];
                struct lte_mib mib;
                if (!lte_pbch_soft_bits(ni, nq, got, LTE_SAMPLE_RATE_HZ, &cell,
                                        at, ports[p], soft, NULL) ||
                    !lte_mib_decode(soft, cell.pci, &mib))
                    continue;
                cfg->pci = cell.pci;
                cfg->prb = mib.bandwidth_prb;
                cfg->ports = mib.antenna_ports;
                cfg->phich_sixths = mib.phich_resource_sixths;
                cfg->phich_extended = mib.phich_extended;
                *offset_hz = cell.frequency_offset_hz;
                read = 1;
            }
    }
    free(wi);
    free(wq);
    free(ni);
    free(nq);
    rewind(file);
    return read;
}

static double seconds_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

int main(int argc, char **argv) {
    static const char *const names[] = {"no whole subframe 5",
                                        "no message in it", "bad parity",
                                        "read"};
    struct lte_control_config cfg;
    struct lte_sib1_block first, block;
    struct device_profile device;
    int counts[4] = {0}, blocks = 0, different = 0, factor;
    double rate, offset = 0.0, spent = 0.0, worst = 0.0;
    size_t got;
    FILE *file;

    if (argc < 3 || argc > 4 ||
        (argc == 4 && strcmp(argv[3], "identity")) ||
        (rate = atof(argv[2])) <= 0.0) {
        fprintf(stderr, "usage: %s capture.bin sample_rate [identity]\n",
                argv[0]);
        return 2;
    }
    factor = (int)(rate / LTE_SAMPLE_RATE_HZ + 0.5);
    if (factor < 1 || factor > LTE_MAX_RATE_FACTOR ||
        rate != factor * LTE_SAMPLE_RATE_HZ) {
        fprintf(stderr, "%s is not 1.92 MS/s times a power of two\n", argv[2]);
        return 2;
    }
    file = probe_capture_open(argv[1], rate, &device);
    if (!file)
        return 1;
    if (!identify(file, &device, factor, &cfg, &offset)) {
        printf("no cell with a Master Information Block\n");
        return 1;
    }
    printf("cell %d  %d blocks  %d ports\n", cfg.pci, cfg.prb, cfg.ports);

    while ((got = probe_capture_read(file, &device, si, sq, NULL,
                                     SAMPLE_BLOCK_PAIRS)) ==
           SAMPLE_BLOCK_PAIRS) {
        double began = seconds_now(), took;
        struct lte_sib1_samples in = {si, sq, got, rate, 0.0, 0};
        int result = lte_sib1_find(&in, &cfg, NULL, offset, &work, NULL,
                                   &block);
        took = seconds_now() - began;
        spent += took;
        if (took > worst)
            worst = took;
        if (result < 0) {
            printf("this rate does not suit a cell of %d blocks\n", cfg.prb);
            return 1;
        }
        blocks++;
        counts[block.status]++;
        if (block.status != LTE_SIB1_READ)
            continue;
        if (counts[LTE_SIB1_READ] == 1)
            first = block;
        else if (block.bit_count != first.bit_count ||
                 memcmp(block.bits, first.bits, (size_t)first.bit_count))
            different++;
        if (counts[LTE_SIB1_READ] <= 8)
            printf("block %3d  cfi %d (%.2f)  format %s  level %d  %d blocks "
                   "%s  version %d  %d bits  offset %.0f Hz\n", blocks,
                   block.cfi, block.cfi_score,
                   block.format == LTE_DCI_1A ? "1A" : "1C", block.level,
                   block.blocks, block.distributed ? "distributed" : "localised",
                   block.redundancy, block.bit_count,
                   block.frequency_offset_hz);
    }
    fclose(file);
    if (!blocks)
        return 1;
    for (factor = 0; factor < 4; factor++)
        printf("%-20s %4d of %d blocks\n", names[factor], counts[factor],
               blocks);
    if (counts[LTE_SIB1_READ]) {
        struct lte_sib1_message said;
        int n;

        printf("messages unlike the first: %d\n", different);
        if (!lte_sib1_parse(first.bits, first.bit_count, &said)) {
            printf("the block passed its parity and is not this message\n");
        } else {
            for (n = 0; n < said.plmn_count; n++)
                printf("operator %s %s%s\n", said.plmn[n].mcc,
                       said.plmn[n].mnc,
                       said.plmn[n].reserved ? " (reserved)" : "");
            printf("band %d  %s\n", said.band,
                   said.barred ? "barred" : "not barred");
            if (argc == 4)
                printf("tracking area %d  cell identity %u\n",
                       said.tracking_area, said.cell_identity);
        }
    }
    printf("%.1f ms a block, %.1f at worst, for %.1f ms of signal\n",
           1e3 * spent / blocks, 1e3 * worst,
           1e3 * SAMPLE_BLOCK_PAIRS / rate);
    return 0;
}
