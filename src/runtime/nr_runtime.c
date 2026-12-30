#define _POSIX_C_SOURCE 200809L

/*
 * The 5G band scan's hands: the tuner and the samples. nr_scan.h decides where
 * to look and what stays; nr_dsp.c finds the cells and nr_sib1.c says whose
 * they are.
 *
 * A look needs 80 ms unbroken and a block is 8.5 at most, with blocks
 * dropped whenever this thread is busy. So the samples come from the ring,
 * which the worker fills whatever this thread is doing.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "core/iq_ring.h"
#include "core/sdr_dsp.h"
#include "core/capture_sidecar.h"
#include "runtime/app.h"
#include "runtime/debug_log.h"
#include "runtime/runtime.h"
#include "tech/lte_dsp.h"
#include "tech/nr_sib1.h"

/* A look that has not arrived by now is not going to. */
#define LOOK_LIMIT_SECONDS 3.0
#define CELLS_A_LOOK 16
/* Every direction of every other frame. */
#define CONTROL_LOOKS 80
#define WIDE_LOOK_PAIRS (2 * NR_SCAN_LOOK_PAIRS)

/* As received, at either rate, and as searched, which is the same samples or
   a copy at half the rate. */
struct look {
    float *i, *q, *magnitude;
    size_t pairs;
    float *half_i, *half_q;
    const float *search_i, *search_q;
    /* What each listed cell has said of SIB1 without its reading yet, in the
       list's order. */
    struct nr_shared_sum *sums;
};

static void look_free(struct look *look) {
    free(look->i);
    free(look->q);
    free(look->magnitude);
    free(look->half_i);
    free(look->half_q);
    free(look->sums);
}

static int look_make(struct look *look) {
    look->i = malloc(WIDE_LOOK_PAIRS * sizeof(float));
    look->q = malloc(WIDE_LOOK_PAIRS * sizeof(float));
    look->magnitude = malloc(WIDE_LOOK_PAIRS * sizeof(float));
    look->half_i = malloc(NR_SCAN_LOOK_PAIRS * sizeof(float));
    look->half_q = malloc(NR_SCAN_LOOK_PAIRS * sizeof(float));
    look->sums = calloc(NR_SCAN_MAX_FOUND, sizeof(*look->sums));
    return look->i && look->q && look->magnitude && look->half_i &&
           look->half_q && look->sums ? 0 : -1;
}

static int look_is_wide(const struct look *look) {
    return look->pairs == WIDE_LOOK_PAIRS;
}

/*
 * 80 ms from now on, into `look`. Returns 1 with them, 0 when there are no more
 * to be had -- a capture's end, or a stop -- and -1 having said why.
 */
static int look_take(struct app *app, struct look *look) {
    struct timespec tick = { 0, 2 * 1000000L };
    double limit = monotonic_seconds() + LOOK_LIMIT_SECONDS;
    uint64_t began = acquisition_stream_position(&app->acq);

    look->pairs = app->applied.sample_rate_hz == NR_WIDE_RATE_HZ
                      ? WIDE_LOOK_PAIRS : NR_SCAN_LOOK_PAIRS;
    ring_follow_tuning(app);
    while (!stop_requested()) {
        struct slot_snapshot snapshot;
        struct iq_snapshot *held;
        uint64_t at;
        size_t got;

        /* Only so that a capture's worker goes on; the ring has the block. */
        consume_latest(&app->acq, &snapshot);
        if (snapshot.worker_failed) {
            fprintf(stderr, "Acquisition failed: %s\n", snapshot.worker_error);
            return -1;
        }
        at = acquisition_stream_position(&app->acq);
        switch (nr_look_step(at - began >= ACQUISITION_BREAK_PAIRS,
                             iq_ring_available_seconds(&app->acq.ring),
                             snapshot.worker_done,
                             monotonic_seconds() > limit)) {
        case NR_LOOK_AFRESH:
            began = at;
            ring_follow_tuning(app);
            continue;
        case NR_LOOK_WAIT:
            nanosleep(&tick, NULL);
            continue;
        case NR_LOOK_NO_MORE:
            return 0;
        case NR_LOOK_LATE:
            fprintf(stderr, "The receiver gave no unbroken %.0f ms in "
                            "%.0f s; is it on a USB 3 port?\n",
                    NR_SCAN_LOOK_SECONDS * 1e3, LOOK_LIMIT_SECONDS);
            return -1;
        case NR_LOOK_READY:
            break;
        }
        held = iq_ring_extract_snapshot(&app->acq.ring, 0.0,
                                        NR_SCAN_LOOK_SECONDS);
        /* A break since the test above may be in what was just taken. */
        if (acquisition_stream_position(&app->acq) - began >=
            ACQUISITION_BREAK_PAIRS) {
            iq_snapshot_free(held);
            continue;
        }
        got = held ? sdr_dsp_convert_iq(&app->device, held->data,
                                        held->byte_count, look->i, look->q,
                                        look->magnitude, look->pairs)
                   : 0;
        iq_snapshot_free(held);
        if (got == look->pairs) {
            look->search_i = look->i;
            look->search_q = look->q;
            if (look_is_wide(look)) {
                lte_decimate(look->i, look->q, look->pairs, 2, look->half_i,
                             look->half_q, NR_SCAN_LOOK_PAIRS);
                look->search_i = look->half_i;
                look->search_q = look->half_q;
            }
            return 1;
        }
        fprintf(stderr, "Could not read the kept samples.\n");
        return -1;
    }
    return 0;
}

/* The cells in a look, with what their broadcast says. */
static int look_search(const struct look *look, const double *references,
                       int count, struct nr_cell *cells) {
    int k, found = nr_cell_search(look->search_i, look->search_q,
                                  NR_SCAN_LOOK_PAIRS, references, count, cells,
                                  CELLS_A_LOOK, NULL);

    for (k = 0; k < found; k++) {
        nr_broadcast_read(look->search_i, look->search_q, NR_SCAN_LOOK_PAIRS,
                          &cells[k]);
        debug_log_write("nr-scan", "reference %+.0f Hz pci %d pss %.3f "
                        "sss %.3f next %.3f read %d of %d",
                        cells[k].reference_hz, cells[k].pci,
                        (double)cells[k].pss, (double)cells[k].sss,
                        (double)cells[k].sss_next, cells[k].reads,
                        cells[k].periods);
    }
    return found;
}

/* What `cell` says in SIB1, if this look holds one that reads, alone or with
   those before it. */
static int read_sib1(const struct look *look, double centre_hz,
                     const struct nr_cell *cell, struct nr_shared_sum *sum,
                     struct nr_sib1_message *out) {
    static struct nr_control_look places[CONTROL_LOOKS];
    static struct nr_sib1_block block;
    int k, pointed = 0;
    int count = nr_control_find(look->i, look->q, look->pairs, cell, places,
                                CONTROL_LOOKS);

    for (k = 0; k < count; k++) {
        if (!places[k].read)
            continue;
        pointed++;
        if (nr_sib1_read(look->i, look->q, look->pairs, centre_hz, cell,
                         &places[k], sum, &block) == 1 &&
            nr_sib1_parse(block.bits, block.count, out))
            break;
    }
    /* Not the tracking area or cell identity: they name a mast. */
    debug_log_write("nr-scan", "sib1 pci %d places %d pointed %d added %d "
                    "read %d", cell->pci, count, pointed, sum->count,
                    k < count);
    return k < count;
}

/* Whose the cells of a look are, if it is wide enough to hold that. */
static void look_ask_whose(const struct look *look, double centre_hz,
                           const double *references, int count,
                           const struct nr_cell *cells, int found,
                           struct nr_scan_list *list) {
    int k;

    if (!look_is_wide(look))
        return;
    for (k = 0; k < count; k++)
        nr_scan_sib1_looked(list, nr_gscn_at(centre_hz + references[k]));
    for (k = 0; k < found; k++) {
        int gscn = nr_gscn_at(centre_hz + cells[k].reference_hz);
        struct nr_found_cell *known = nr_scan_sib1_cell(list, gscn, &cells[k]);
        struct nr_sib1_message said;

        if (known && nr_scan_sib1_standing(known) == NR_SIB1_UNREAD &&
            read_sib1(look, centre_hz, &cells[k],
                      &look->sums[known - list->found], &said))
            known->sib1 = said;
    }
}

static int tune(struct app *app, double hz, uint32_t rate_hz) {
    if (!app->receiver_mode)
        return 0;
    if (retune_receiver_at_rate(app, (uint32_t)lround(hz), rate_hz,
                                app->applied.ppm) < 0) {
        fprintf(stderr, "Could not tune %.3f MHz at %.2f MS/s: %s\n", hz / 1e6,
                rate_hz / 1e6, app->receiver_error);
        return -1;
    }
    if (app->applied.sample_rate_hz != rate_hz) {
        fprintf(stderr, "The receiver samples at %u and not %u.\n",
                app->applied.sample_rate_hz, rate_hz);
        return -1;
    }
    return 0;
}

/* What the capture's sidecar says against the scan, if anything. */
static int capture_fits(const struct app *app) {
    struct capture_sidecar said;

    if (capture_sidecar_read(app->options.file_path, &said) < 0)
        return 0;
    if (!nr_capture_rate_ok(said.sample_rate_hz,
                            app->applied.sample_rate_hz)) {
        fprintf(stderr, "This capture is at %.3f MS/s and not %.2f. A scan "
                        "takes %.2f, or %.2f with --sample-rate %d.\n",
                said.sample_rate_hz / 1e6,
                app->applied.sample_rate_hz / 1e6, NR_SAMPLE_RATE_HZ / 1e6,
                NR_WIDE_RATE_HZ / 1e6, NR_WIDE_RATE_HZ);
        return 0;
    }
    if (!nr_capture_tuning_ok(said.center_frequency_hz,
                              app->applied.frequency_hz)) {
        fprintf(stderr, "This capture was tuned to %.3f MHz and not %.3f.\n",
                said.center_frequency_hz / 1e6,
                app->applied.frequency_hz / 1e6);
        return 0;
    }
    return 1;
}

static int in_reach(const struct app *app, const struct nr_band *band) {
    const struct device_profile *device = &app->device;

    if (!app->receiver_mode) {
        double references[NR_SCAN_PER_TUNING];

        if (!capture_fits(app))
            return 0;
        if (nr_scan_references(band, app->applied.frequency_hz, references))
            return 1;
        fprintf(stderr, "%.3f MHz is not in 5G band %d.\n",
                app->applied.frequency_hz / 1e6, band->band);
        return 0;
    }
    if (nr_band_reachable(band, device->tune_lower_hz, device->tune_upper_hz,
                          device->rate_max_hz))
        return 1;
    fprintf(stderr, "This receiver cannot scan 5G band %d: that takes "
                    "%.0f to %.0f MHz at %.2f MS/s.\n", band->band,
            nr_gscn_hz(band->gscn_low) / 1e6, nr_gscn_hz(band->gscn_high) / 1e6,
            NR_SAMPLE_RATE_HZ / 1e6);
    return 0;
}

/* Ask again about every frequency with something not yet read. Returns -1
   having said why, and 0 otherwise, asked or not. */
static int confirm(struct app *app, struct look *look,
                   struct nr_scan_list *list) {
    int gscn;

    while (!stop_requested() && (gscn = nr_scan_next(list)) >= 0) {
        struct nr_cell cells[CELLS_A_LOOK];
        double reference;
        int found;

        if (tune(app, nr_gscn_hz(gscn), NR_SAMPLE_RATE_HZ) < 0)
            return -1;
        reference = nr_gscn_hz(gscn) - app->applied.frequency_hz;
        found = look_take(app, look);
        if (found <= 0)
            return found;
        found = look_search(look, &reference, 1, cells);
        nr_scan_ask_again(list, gscn, cells, found);
        look_ask_whose(look, app->applied.frequency_hz, &reference, 1, cells,
                       found, list);
    }
    return 0;
}

/* Look again, wider, at every frequency with a cell that read, for whose it
   is. Returns as confirm() does. */
static int ask_whose(struct app *app, struct look *look,
                     struct nr_scan_list *list) {
    int gscn;

    if (app->receiver_mode ? app->device.rate_max_hz < NR_WIDE_RATE_HZ
                           : app->applied.sample_rate_hz != NR_WIDE_RATE_HZ)
        return 0;
    while (!stop_requested() && (gscn = nr_scan_next_sib1(list)) >= 0) {
        struct nr_cell cells[CELLS_A_LOOK];
        double reference;
        int found;

        if (tune(app, nr_gscn_hz(gscn), NR_WIDE_RATE_HZ) < 0)
            return -1;
        reference = nr_gscn_hz(gscn) - app->applied.frequency_hz;
        found = look_take(app, look);
        if (found <= 0)
            return found;
        found = look_search(look, &reference, 1, cells);
        look_ask_whose(look, app->applied.frequency_hz, &reference, 1, cells,
                       found, list);
    }
    return 0;
}

int nr_scan_run(struct app *app, const struct nr_band *band,
                struct nr_scan_list *list, int *looks) {
    struct look look;
    int tunings = app->receiver_mode ? nr_scan_tunings(band) : 1;
    int t, result = -1;

    memset(list, 0, sizeof(*list));
    *looks = 0;
    if (!in_reach(app, band))
        return -1;
    if (look_make(&look) < 0) {
        fprintf(stderr, "Out of memory.\n");
        goto done;
    }
    debug_log_write("nr-scan", "begin band %d, %d tunings", band->band,
                    tunings);
    fprintf(stderr, "Scanning 5G band %d: %d tunings.\n", band->band, tunings);
    for (t = 0; t < tunings && !stop_requested(); t++) {
        struct nr_cell cells[CELLS_A_LOOK];
        double references[NR_SCAN_PER_TUNING];
        double centre;
        int count, found;

        if (tune(app, nr_gscn_hz(nr_scan_centre(band, t)),
                 NR_SAMPLE_RATE_HZ) < 0)
            goto done;
        centre = app->applied.frequency_hz;
        found = look_take(app, &look);
        if (found < 0)
            goto done;
        if (!found)
            break;
        count = nr_scan_references(band, centre, references);
        found = look_search(&look, references, count, cells);
        nr_scan_take(list, centre, cells, found);
        look_ask_whose(&look, centre, references, count, cells, found, list);
        (*looks)++;
    }
    if (!*looks && !stop_requested()) {
        fprintf(stderr, "This capture is shorter than the %.0f ms a look "
                        "takes.\n", NR_SCAN_LOOK_SECONDS * 1e3);
        goto done;
    }
    result = confirm(app, &look, list);
    nr_scan_settle(list);
    /* The list has moved. */
    memset(look.sums, 0, NR_SCAN_MAX_FOUND * sizeof(*look.sums));
    if (!result)
        result = ask_whose(app, &look, list);
    if (stop_requested())
        fprintf(stderr, "Stopped before the end.\n");
done:
    nr_scan_settle(list);
    debug_log_write("nr-scan", "end, %d found, %d dropped, result %d",
                    list->count, list->dropped, result);
    look_free(&look);
    return result;
}
