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

#include "core/iq_ring.h"
#include "core/sdr_dsp.h"
#include "core/capture_sidecar.h"
#include "runtime/app.h"
#include "runtime/debug_log.h"
#include "runtime/runtime.h"
#include "tech/lte_dsp.h"
#include "tech/nr_sib1.h"

/* The one band whose raster is known. */
#define NR_VIEW_BAND 78
/* A look that has not arrived by now is not going to. */
#define LOOK_LIMIT_SECONDS 3.0
#define CELLS_A_LOOK 16
/* Every direction of every other frame. */
#define CONTROL_LOOKS 80
#define WIDE_LOOK_PAIRS (2 * NR_SCAN_LOOK_PAIRS)

struct nr_look {
    int waiting;                 /* for its samples */
    /* The stream's position when the ring was last emptied: a break since is
       in what the ring holds. */
    uint64_t kept_from;
    double limit;
    uint32_t tuned_hz, tuned_rate_hz;
    /* As received, at either rate, and as searched, which is the same samples
       or a copy at half the rate. */
    float *i, *q, *magnitude;
    size_t pairs;
    float *half_i, *half_q;
    const float *search_i, *search_q;
};

static void look_free(struct nr_look *look) {
    if (!look)
        return;
    free(look->i);
    free(look->q);
    free(look->magnitude);
    free(look->half_i);
    free(look->half_q);
    free(look);
}

static struct nr_look *look_make(void) {
    struct nr_look *look = calloc(1, sizeof(*look));

    if (!look)
        return NULL;
    look->i = malloc(WIDE_LOOK_PAIRS * sizeof(float));
    look->q = malloc(WIDE_LOOK_PAIRS * sizeof(float));
    look->magnitude = malloc(WIDE_LOOK_PAIRS * sizeof(float));
    look->half_i = malloc(NR_SCAN_LOOK_PAIRS * sizeof(float));
    look->half_q = malloc(NR_SCAN_LOOK_PAIRS * sizeof(float));
    if (look->i && look->q && look->magnitude && look->half_i && look->half_q)
        return look;
    look_free(look);
    return NULL;
}

static int look_is_wide(const struct nr_look *look) {
    return look->pairs == WIDE_LOOK_PAIRS;
}

/* Keep samples from here on. */
static void keep_afresh(struct app *app) {
    app->nr.scan.look->kept_from = acquisition_stream_position(&app->acq);
    ring_follow_tuning(app);
}

static void look_start(struct app *app) {
    struct nr_look *look = app->nr.scan.look;

    look->pairs = app->applied.sample_rate_hz == NR_WIDE_RATE_HZ
                      ? WIDE_LOOK_PAIRS : NR_SCAN_LOOK_PAIRS;
    look->limit = monotonic_seconds() + LOOK_LIMIT_SECONDS;
    look->waiting = 1;
    /* A capture has only so many samples, and those that came during the last
       search are as good as any. */
    if (app->receiver_mode)
        keep_afresh(app);
}

/* Whether a served recording has gone round to where the scan began: what is
   newest has then been heard before. */
static int recording_heard(struct app *app) {
    uint64_t heard = acquisition_stream_position(&app->acq) -
                     app->nr.scan.began;

    if (app->receiver_mode || !app->acq.capture_loop ||
        !app->acq.bytes_per_pair)
        return 0;
    return heard % ACQUISITION_BREAK_PAIRS >
           app->acq.capture_bytes / app->acq.bytes_per_pair;
}

/*
 * The newest 80 ms, once the ring holds that much, into the look. Returns 1
 * with them, 0 while they are still coming, and -1 when they are not going to,
 * with `problem` set unless that is only a capture's end.
 */
static int look_take(struct app *app, int ended) {
    struct nr_band_scan *scan = &app->nr.scan;
    struct nr_look *look = scan->look;
    struct iq_snapshot *held;
    uint64_t at = acquisition_stream_position(&app->acq);
    int heard = recording_heard(app);
    size_t got;

    switch (nr_look_step(at - look->kept_from >= ACQUISITION_BREAK_PAIRS,
                         heard ? 0.0
                               : iq_ring_available_seconds(&app->acq.ring),
                         ended || heard, monotonic_seconds() > look->limit)) {
    case NR_LOOK_AFRESH:
        keep_afresh(app);
        return 0;
    case NR_LOOK_WAIT:
        return 0;
    case NR_LOOK_NO_MORE:
        return -1;
    case NR_LOOK_LATE:
        snprintf(scan->problem, sizeof(scan->problem),
                 app->receiver_mode
                     ? "The receiver gave no unbroken %.0f ms in %.0f s; is it "
                       "on a USB 3 port?"
                     : "This recording gave no unbroken %.0f ms in %.0f s.",
                 NR_SCAN_LOOK_SECONDS * 1e3, LOOK_LIMIT_SECONDS);
        return -1;
    case NR_LOOK_READY:
        break;
    }
    held = iq_ring_extract_snapshot(&app->acq.ring, 0.0, NR_SCAN_LOOK_SECONDS);
    /* A break since the test above may be in what was just taken. */
    if (acquisition_stream_position(&app->acq) - look->kept_from >=
        ACQUISITION_BREAK_PAIRS) {
        iq_snapshot_free(held);
        return 0;
    }
    got = held ? sdr_dsp_convert_iq(&app->device, held->data, held->byte_count,
                                    look->i, look->q, look->magnitude,
                                    look->pairs)
               : 0;
    iq_snapshot_free(held);
    /* The next look is at other samples. */
    if (!app->receiver_mode)
        keep_afresh(app);
    if (got != look->pairs) {
        snprintf(scan->problem, sizeof(scan->problem),
                 "Could not read the kept samples.");
        return -1;
    }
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

/* The cells in a look, with what their broadcast says. */
static int look_search(const struct nr_look *look, const double *references,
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
static int read_sib1(const struct nr_look *look, double centre_hz,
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
static void look_ask_whose(const struct nr_look *look, double centre_hz,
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

        if (known && !known->sib1.plmn_count &&
            nr_mib_has_sib1(&known->cell.mib) &&
            read_sib1(look, centre_hz, &cells[k], &known->heard, &said))
            known->sib1 = said;
    }
}

/* Tune, for the next look or after the last. `problem` is set when it does not
   go, unless it already says why the scan ended. */
static int tune(struct app *app, double hz, uint32_t rate_hz) {
    struct nr_band_scan *scan = &app->nr.scan;
    char why[sizeof(scan->problem)] = "";

    if (app->receiver_mode) {
        if (retune_receiver_at_rate(app, (uint32_t)lround(hz), rate_hz,
                                    app->applied.ppm) < 0)
            snprintf(why, sizeof(why),
                     "Could not tune %.3f MHz at %.2f MS/s: %.120s", hz / 1e6,
                     rate_hz / 1e6, app->receiver_error);
        else if (app->applied.sample_rate_hz != rate_hz)
            snprintf(why, sizeof(why), "The receiver samples at %u and not %u.",
                     app->applied.sample_rate_hz, rate_hz);
    }
    if (why[0] && !scan->problem[0])
        memcpy(scan->problem, why, sizeof(why));
    return why[0] ? -1 : 0;
}

/* What the capture's sidecar says against the scan, if anything. */
static int capture_fits(struct app *app) {
    char *why = app->nr.scan.problem;
    size_t cap = sizeof(app->nr.scan.problem);
    struct capture_sidecar said;

    if (capture_sidecar_read(app->options.file_path, &said) < 0) {
        snprintf(why, cap, "This capture's sidecar does not say what "
                           "its samples are.");
        return 0;
    }
    if (!nr_capture_rate_ok(said.sample_rate_hz,
                            app->applied.sample_rate_hz)) {
        snprintf(why, cap, "This capture is at %.3f MS/s and not %.2f. A scan "
                           "takes %.2f, or %.2f with --sample-rate %d.",
                 said.sample_rate_hz / 1e6, app->applied.sample_rate_hz / 1e6,
                 NR_SAMPLE_RATE_HZ / 1e6, NR_WIDE_RATE_HZ / 1e6,
                 NR_WIDE_RATE_HZ);
        return 0;
    }
    if (!nr_capture_tuning_ok(said.center_frequency_hz,
                              app->applied.frequency_hz)) {
        snprintf(why, cap, "This capture was tuned to %.3f MHz and not %.3f.",
                 said.center_frequency_hz / 1e6,
                 app->applied.frequency_hz / 1e6);
        return 0;
    }
    return 1;
}

static int receiver_reaches(const struct app *app, const struct nr_band *band) {
    return nr_band_reachable(band, app->device.tune_lower_hz,
                             app->device.tune_upper_hz,
                             app->device.rate_max_hz);
}

static int in_reach(struct app *app, const struct nr_band *band) {
    char *why = app->nr.scan.problem;
    size_t cap = sizeof(app->nr.scan.problem);
    double references[NR_SCAN_PER_TUNING];

    if (app->receiver_mode) {
        if (receiver_reaches(app, band))
            return 1;
        nr_scan_say_unreachable(band, why, cap);
        return 0;
    }
    if (!nr_scan_references(band, app->applied.frequency_hz, references)) {
        snprintf(why, cap, "%.3f MHz is not in 5G band %d.",
                 app->applied.frequency_hz / 1e6, band->band);
        return 0;
    }
    if (!nr_scan_rate_ok(app->applied.sample_rate_hz)) {
        snprintf(why, cap, "5G takes %.2f or %.2f MS/s, and this capture is "
                           "played at %.3f.", NR_SAMPLE_RATE_HZ / 1e6,
                 NR_WIDE_RATE_HZ / 1e6, app->applied.sample_rate_hz / 1e6);
        return 0;
    }
    return capture_fits(app);
}

int nr_scan_can_start(const struct app *app, const struct nr_band *band) {
    double references[NR_SCAN_PER_TUNING];

    return app->receiver_mode
               ? receiver_reaches(app, band)
               : nr_scan_rate_ok(app->applied.sample_rate_hz) &&
                 nr_scan_references(band, app->applied.frequency_hz,
                                    references) > 0;
}

static void finish(struct app *app) {
    struct nr_band_scan *scan = &app->nr.scan;

    nr_scan_settle(&scan->list);
    debug_log_write("nr-scan", "end, %d found, %d dropped%s%s",
                    scan->list.count, scan->list.dropped,
                    scan->stopped ? ", stopped" : "",
                    scan->problem[0] ? ", failed" : "");
    look_free(scan->look);
    scan->look = NULL;
    scan->phase = NR_SCAN_IDLE;
}

int nr_scan_running(const struct app *app) {
    return app->nr.scan.phase != NR_SCAN_IDLE;
}

int nr_scan_begin(struct app *app, const struct nr_band *band) {
    struct nr_band_scan *scan = &app->nr.scan;

    if (nr_scan_running(app))
        return 0;
    memset(scan, 0, sizeof(*scan));
    if (!in_reach(app, band))
        return -1;
    scan->look = look_make();
    if (!scan->look) {
        snprintf(scan->problem, sizeof(scan->problem), "Out of memory.");
        return -1;
    }
    scan->band = band;
    scan->tunings = app->receiver_mode ? nr_scan_tunings(band) : 1;
    scan->phase = NR_SCAN_SWEEP;
    scan->began = acquisition_stream_position(&app->acq);
    scan->look->kept_from = scan->began;
    /* What a served recording has kept may have its end and start in it. One
       read from a script is at its start still. */
    if (!app->receiver_mode && app->acq.capture_loop)
        keep_afresh(app);
    debug_log_write("nr-scan", "begin band %d, %d tunings", band->band,
                    scan->tunings);
    return 0;
}

void nr_scan_stop(struct app *app) {
    if (!nr_scan_running(app))
        return;
    app->nr.scan.stopped = 1;
    finish(app);
}

/* Go to the next look there is to take. Returns 0 when there is none, or the
   receiver would not go. */
static int next_look(struct app *app) {
    struct nr_band_scan *scan = &app->nr.scan;
    uint32_t rate = NR_SAMPLE_RATE_HZ;

    if (scan->phase == NR_SCAN_SWEEP) {
        if (scan->tuning < scan->tunings)
            scan->gscn = nr_scan_centre(scan->band, scan->tuning);
        else
            scan->phase = NR_SCAN_CONFIRM;
    }
    if (scan->phase == NR_SCAN_CONFIRM) {
        scan->gscn = nr_scan_next(&scan->list);
        if (scan->gscn < 0) {
            nr_scan_settle(&scan->list);
            scan->phase = NR_SCAN_WHOSE;
        }
    }
    if (scan->phase == NR_SCAN_WHOSE) {
        rate = NR_WIDE_RATE_HZ;
        scan->gscn = nr_scan_can_ask_sib1(app->receiver_mode,
                                          app->device.rate_max_hz,
                                          app->applied.sample_rate_hz)
                         ? nr_scan_next_sib1(&scan->list) : -1;
        if (scan->gscn < 0)
            return 0;
    }
    if (tune(app, nr_gscn_hz(scan->gscn), rate) < 0)
        return 0;
    scan->look->tuned_hz = app->applied.frequency_hz;
    scan->look->tuned_rate_hz = app->applied.sample_rate_hz;
    look_start(app);
    return 1;
}

/* What a look found, onto the list. */
static void look_done(struct app *app) {
    struct nr_band_scan *scan = &app->nr.scan;
    struct nr_cell cells[CELLS_A_LOOK];
    double references[NR_SCAN_PER_TUNING];
    double centre = app->applied.frequency_hz;
    int count = 1, found;

    if (scan->phase == NR_SCAN_SWEEP)
        count = nr_scan_references(scan->band, centre, references);
    else
        references[0] = nr_gscn_hz(scan->gscn) - centre;
    found = look_search(scan->look, references, count, cells);
    if (scan->phase == NR_SCAN_SWEEP) {
        nr_scan_take(&scan->list, centre, cells, found);
        scan->tuning++;
        scan->looks++;
    } else if (scan->phase == NR_SCAN_CONFIRM) {
        nr_scan_ask_again(&scan->list, scan->gscn, cells, found);
    }
    look_ask_whose(scan->look, centre, references, count, cells, found,
                   &scan->list);
}

int nr_scan_step(struct app *app, int ended) {
    struct nr_band_scan *scan = &app->nr.scan;
    int taken;

    if (!nr_scan_running(app))
        return 0;
    if (!scan->look->waiting) {
        if (!next_look(app))
            finish(app);
        return 1;
    }
    if (app->applied.frequency_hz != scan->look->tuned_hz ||
        app->applied.sample_rate_hz != scan->look->tuned_rate_hz) {
        scan->moved = 1;
        snprintf(scan->problem, sizeof(scan->problem),
                 "The scan ended because the receiver was moved.");
        finish(app);
        return 1;
    }
    taken = look_take(app, ended);
    if (!taken)
        return 0;
    scan->look->waiting = 0;
    if (taken > 0) {
        look_done(app);
        return 1;
    }
    if (!scan->looks && !scan->problem[0])
        snprintf(scan->problem, sizeof(scan->problem),
                 "This capture is too short: a look takes %.0f ms unbroken.",
                 NR_SCAN_LOOK_SECONDS * 1e3);
    finish(app);
    return 1;
}

/* ---- The 5G view ---- */

/*
 * Leave the receiver at the search's rate, on the strongest cell there is, or
 * else in the band. It is what the waterfall then shows. Where somebody else
 * put it is where it stays, and only the wider rate is taken back.
 */
static void park(struct app *app, const struct nr_band *band) {
    const struct nr_band_scan *scan = &app->nr.scan;
    int best = nr_scan_strongest(&scan->list);
    double hz = app->applied.frequency_hz;

    if (!app->receiver_mode || !receiver_reaches(app, band))
        return;
    if (scan->moved) {
        if (app->applied.sample_rate_hz == NR_WIDE_RATE_HZ)
            tune(app, hz, NR_SAMPLE_RATE_HZ);
        return;
    }
    if (best >= 0)
        hz = nr_gscn_hz(scan->list.found[best].gscn);
    else if (hz < nr_gscn_hz(band->gscn_low) ||
             hz > nr_gscn_hz(band->gscn_high))
        hz = nr_gscn_hz(nr_scan_centre(band, 0));
    tune(app, hz, NR_SAMPLE_RATE_HZ);
}

const struct nr_band *nr_view_band(void) {
    return nr_band_for_number(NR_VIEW_BAND);
}

void enter_nr(struct app *app) {
    if (receiver_borrow(app, &app->nr.lease_token) < 0)
        return;
    app->nr.scan.moved = 0;
    park(app, nr_view_band());
}

void leave_nr(struct app *app) {
    nr_scan_stop(app);
    receiver_return(app, &app->nr.lease_token);
}

void nr_view_stop(struct app *app) {
    if (!nr_scan_running(app))
        return;
    nr_scan_stop(app);
    park(app, app->nr.scan.band);
}

void update_nr(struct app *app, int ended) {
    if (!nr_scan_running(app))
        return;
    nr_scan_step(app, ended);
    if (!nr_scan_running(app))
        park(app, app->nr.scan.band);
}
