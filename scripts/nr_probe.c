/*
 * What the 5G cell search makes of a recording, one line a stretch of samples.
 *
 *     make probe-nr FILE_NR=captures/x.bin FREQ_NR=3564000000
 *
 * The recording is at 15.36 MS/s, tuned where the second argument says in
 * hertz. PERIODS_NR is how many 20 ms periods a line adds up, 4 as the scan.
 * `refused` is the best identity that did not stand, which on a recording with
 * no 5G in it is how far chance reaches.
 */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "probe_capture.h"
#include "tech/nr_scan.h"

int main(int argc, char **argv) {
    static struct nr_cell cells[16];
    const struct nr_band *band = nr_band_for_number(78);
    struct device_profile device;
    double references[NR_SCAN_PER_TUNING], centre = 0.0;
    size_t pairs = NR_SCAN_LOOK_PAIRS;
    float *i, *q;
    FILE *file;
    int look, count;

    if (argc < 3 || !(centre = atof(argv[2]))) {
        fprintf(stderr, "usage: nr_probe capture.bin centre_hz [periods]\n");
        return 2;
    }
    if (argc > 3 && atoi(argv[3]) > 0)
        pairs = (size_t)atoi(argv[3]) * NR_PERIOD_SAMPLES;
    file = probe_capture_open(argv[1], NR_SAMPLE_RATE_HZ, &device);
    i = malloc(pairs * sizeof(*i));
    q = malloc(pairs * sizeof(*q));
    if (!file || !i || !q)
        return 1;
    count = nr_scan_references(band, centre, references);
    for (look = 0; probe_capture_read(file, &device, i, q, NULL, pairs) ==
                   pairs; look++) {
        struct nr_cell no;
        clock_t began = clock();
        int n, found = nr_cell_search(i, q, pairs, references, count, cells,
                                      16, &no);

        printf("look %d found %d refused %d %.3f %.3f factor %.2f ms %.0f\n",
               look, found, no.pci, no.sss, no.sss_next,
               no.sss / no.sss_next,
               1e3 * (double)(clock() - began) / CLOCKS_PER_SEC);
        for (n = 0; n < found; n++) {
            int p;

            printf("  cell %d at_hz %.0f pss %.3f sss %.3f next %.3f "
                   "factor %.2f offset_hz %+.0f ms %.2f\n", cells[n].pci,
                   centre + cells[n].reference_hz, cells[n].pss, cells[n].sss,
                   cells[n].sss_next, cells[n].sss / cells[n].sss_next,
                   cells[n].offset_hz, cells[n].at_seconds * 1e3);
            for (p = 0; p < cells[n].periods; p++) {
                float soft[NR_MIB_SOFT_BITS], fit;
                struct nr_mib mib;
                int index = nr_broadcast_soft(i, q, pairs, &cells[n], p, soft,
                                              &fit);

                if (index < 0)
                    continue;
                printf("    period %d index %d fit %.2f ", p, index, fit);
                if (nr_mib_decode(soft, cells[n].pci, index, &mib))
                    printf("frame %d half %d offset %d spacing %d pilot %d "
                           "control %d search %d barred %d same %d\n",
                           mib.frame_number, mib.second_half,
                           mib.subcarrier_offset, mib.common_spacing_khz,
                           mib.first_pilot_symbol, mib.control_set,
                           mib.search_space, mib.barred,
                           mib.same_frequency_allowed);
                else
                    printf("no parity\n");
            }
        }
    }
    fclose(file);
    free(i);
    free(q);
    return 0;
}
