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

/* The one a reader starts at. */
#define NR_VIEW_BAND 78
/* From one look at the cell being shown to the next. */
#define WATCH_EVERY_SECONDS 0.5
/* A look that has not arrived by now is not going to. */
#define LOOK_LIMIT_SECONDS 3.0
#define CELLS_A_LOOK 16
/* Every direction of every other frame. */
#define CONTROL_LOOKS 80
/* As many at either spacing. */
#define WIDE_LOOK_PAIRS                                                       \
    (NR_SCAN_LOOK_PAIRS * (NR_WIDE_RATE_HZ / NR_SAMPLE_RATE_HZ))

struct nr_look {
    int waiting;                 /* for its samples */
    /* The stream's position when the ring was last emptied: a break since is
       in what the ring holds. */
    uint64_t kept_from;
    double limit;
    double due;                  /* when it should end, or 0 */
    double ended_at;             /* and when it did */
    uint32_t tuned_hz, tuned_rate_hz;
    double tuned_ppm;            /* the watch's: a scan is over sooner */
    /* As received, less any SIB1 taken out, and as searched, which is the same
       samples or a copy at the search's rate. */
    float *i, *q, *magnitude;
    int spacing_khz;
    int factor;                  /* the one rate over the other */
    size_t pairs;
    float *narrow_i, *narrow_q;
    const float *search_i, *search_q;
};

static void look_free(struct nr_look *look) {
    if (!look)
        return;
    free(look->i);
    free(look->q);
    free(look->magnitude);
    free(look->narrow_i);
    free(look->narrow_q);
    free(look);
}

static struct nr_look *look_make(void) {
    struct nr_look *look = calloc(1, sizeof(*look));

    if (!look)
        return NULL;
    look->i = malloc(WIDE_LOOK_PAIRS * sizeof(float));
    look->q = malloc(WIDE_LOOK_PAIRS * sizeof(float));
    look->magnitude = malloc(WIDE_LOOK_PAIRS * sizeof(float));
    look->narrow_i = malloc(NR_SCAN_LOOK_PAIRS * sizeof(float));
    look->narrow_q = malloc(NR_SCAN_LOOK_PAIRS * sizeof(float));
    if (look->i && look->q && look->magnitude && look->narrow_i &&
        look->narrow_q)
        return look;
    look_free(look);
    return NULL;
}

static int look_is_wide(const struct nr_look *look) {
    return look->pairs == WIDE_LOOK_PAIRS;
}

/* How much of the stream a look at a block of this spacing is. */
static void look_size(struct nr_look *look, int spacing_khz,
                      uint32_t rate_hz) {
    look->spacing_khz = spacing_khz;
    look->factor = (int)rate_hz / nr_rate_hz(spacing_khz);
    /* The buffers hold no more than the wide rate's. */
    if (look->factor < 1 || rate_hz > NR_WIDE_RATE_HZ)
        look->factor = 1;
    look->pairs = nr_scan_look_pairs(spacing_khz) * (size_t)look->factor;
}

/* Keep samples from here on. */
static void keep_afresh(struct app *app) {
    app->nr.scan.look->kept_from = acquisition_stream_position(&app->acq);
    app->nr.scan.look->due = 0.0;
    ring_follow_tuning(app);
}

static void look_start(struct app *app) {
    struct nr_look *look = app->nr.scan.look;

    look_size(look, app->nr.scan.band->spacing_khz,
              app->applied.sample_rate_hz);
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

/* `held` as floats, at the rate it came in and at the search's. Returns 0 when
   it is not a whole look. */
static int look_fill(const struct app *app, struct nr_look *look,
                     struct iq_snapshot *held) {
    size_t got = held ? sdr_dsp_convert_iq(&app->device, held->data,
                                           held->byte_count, look->i, look->q,
                                           look->magnitude, look->pairs)
                      : 0;

    iq_snapshot_free(held);
    if (got != look->pairs)
        return 0;
    look->search_i = look->i;
    look->search_q = look->q;
    if (look->factor > 1) {
        lte_decimate(look->i, look->q, look->pairs, look->factor,
                     look->narrow_i, look->narrow_q,
                     nr_scan_look_pairs(look->spacing_khz));
        look->search_i = look->narrow_i;
        look->search_q = look->narrow_q;
    }
    return 1;
}

/* Whether a look that is ready should wait: a receiver's for SIB1 are taken all
   round the cycle it is sent in. A capture's come one after another. */
static int look_is_early(const struct app *app, struct nr_look *look) {
    const struct nr_band_scan *scan = &app->nr.scan;
    double now = monotonic_seconds();

    if (scan->phase != NR_SCAN_WHOSE || !app->receiver_mode)
        return 0;
    if (look->due <= 0.0)
        look->due = nr_scan_sib1_due(&scan->list, scan->gscn, now);
    return now < look->due;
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
    int heard = recording_heard(app), filled;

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
        if (look_is_early(app, look))
            return 0;
        break;
    }
    look->ended_at = monotonic_seconds();
    held = iq_ring_extract_snapshot(&app->acq.ring, 0.0, NR_SCAN_LOOK_SECONDS);
    /* A break since the test above may be in what was just taken. */
    if (acquisition_stream_position(&app->acq) - look->kept_from >=
        ACQUISITION_BREAK_PAIRS) {
        iq_snapshot_free(held);
        return 0;
    }
    filled = look_fill(app, look, held);
    /* The next look is at other samples. */
    if (!app->receiver_mode)
        keep_afresh(app);
    if (!filled) {
        snprintf(scan->problem, sizeof(scan->problem),
                 "Could not read the kept samples.");
        return -1;
    }
    return 1;
}

static int cell_at(const struct nr_cell *cells, int count, int pci,
                   double reference_hz) {
    int k;

    for (k = 0; k < count; k++)
        if (cells[k].pci == pci && cells[k].reference_hz == reference_hz)
            return k;
    return -1;
}

/* The cells in a look, and those that begin with one of them and that the search
   passed by. One on the list already is asked for by its identity. */
static int look_cells(const struct nr_look *look, double centre_hz,
                      const double *references, int count,
                      const struct nr_scan_list *list,
                      struct nr_cell cells[CELLS_A_LOOK]) {
    size_t pairs = nr_scan_look_pairs(look->spacing_khz);
    int k, n, found = nr_cell_search(look->search_i, look->search_q, pairs,
                                     look->spacing_khz, references, count,
                                     cells, CELLS_A_LOOK, NULL);
    int searched = found;

    for (k = 0; k < searched; k++) {
        double at = cells[k].reference_hz;
        struct nr_cell beside[CELLS_A_LOOK];
        int known[NR_SCAN_MAX_FOUND], known_count = 0, more;

        for (n = 0; n < list->count; n++)
            if (list->found[n].gscn == nr_gscn_at(centre_hz + at) &&
                cell_at(cells, found, list->found[n].cell.pci, at) < 0)
                known[known_count++] = list->found[n].cell.pci;
        more = nr_cells_beside(look->search_i, look->search_q, pairs, &cells[k],
                               known, known_count, beside, CELLS_A_LOOK);
        for (n = 0; n < more && found < CELLS_A_LOOK; n++)
            if (cell_at(cells, found, beside[n].pci, at) < 0)
                cells[found++] = beside[n];
    }
    return found;
}

/* The same with what their broadcast says. */
static int look_search(const struct nr_look *look, double centre_hz,
                       const double *references, int count,
                       const struct nr_scan_list *list, struct nr_cell *cells) {
    size_t pairs = nr_scan_look_pairs(look->spacing_khz);
    int k, found = look_cells(look, centre_hz, references, count, list, cells);

    for (k = 0; k < found; k++) {
        nr_broadcast_read(look->search_i, look->search_q, pairs, &cells[k]);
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
   those before it. With `remove` every one that reads goes out of the look's
   samples, for the cells under it. */
static int read_sib1(struct nr_look *look, double centre_hz,
                     const struct nr_cell *cell, struct nr_shared_sum *sum,
                     int remove, struct nr_sib1_message *out) {
    static struct nr_control_look places[CONTROL_LOOKS];
    static struct nr_sib1_block block;
    int k, pointed = 0, removed = 0, said = 0;
    int count = nr_control_find(look->i, look->q, look->pairs, cell, places,
                                CONTROL_LOOKS);

    for (k = 0; k < count && (remove || !said); k++) {
        if (!places[k].read)
            continue;
        pointed++;
        if (nr_sib1_read(look->i, look->q, look->pairs, centre_hz, cell,
                         &places[k], sum, &block) != 1)
            continue;
        if (!said)
            said = nr_sib1_parse(block.bits, block.count, out);
        if (remove && !nr_sib1_remove(look->i, look->q, look->pairs, cell,
                                      &places[k], &block))
            removed++;
    }
    /* Not the tracking area or cell identity: they name a mast. */
    debug_log_write("nr-scan", "sib1 pci %d places %d pointed %d added %d "
                    "read %d removed %d", cell->pci, count, pointed,
                    sum->count, said, removed);
    return said;
}

/* Whether another cell of a look, on the frequency of `known[k]`, has a SIB1
   still to be read. */
static int another_wanted(struct nr_found_cell *const *known, int count,
                          int k) {
    int n;

    for (n = 0; n < count; n++)
        if (n != k && known[n] && known[n]->gscn == known[k]->gscn &&
            nr_scan_sib1_wanted(known[n]))
            return 1;
    return 0;
}

/*
 * Whose the cells of a look are, if it is wide enough to hold that. Any of them
 * may be under any other, since the search does not order them by level. So
 * what reads is taken out while another on its frequency has not, and a cell
 * that said whose it is in an earlier look is read again for that. Then those
 * left are asked once more; a third time read no more of what was recorded.
 */
static void look_ask_whose(struct nr_look *look, double centre_hz,
                           const double *references, int count,
                           const struct nr_cell *cells, int found,
                           struct nr_scan_list *list) {
    struct nr_found_cell *known[CELLS_A_LOOK];
    int k, again, taken = 0;

    if (!look_is_wide(look))
        return;
    for (k = 0; k < count; k++)
        nr_scan_sib1_looked(list, nr_gscn_at(centre_hz + references[k]),
                            look->ended_at);
    for (k = 0; k < found; k++)
        known[k] = nr_scan_sib1_cell(
            list, nr_gscn_at(centre_hz + cells[k].reference_hz), &cells[k]);
    for (again = 0; again < 2 && (!again || taken); again++)
        for (k = 0; k < found; k++) {
            struct nr_sib1_message said;
            int wanted = known[k] && nr_scan_sib1_wanted(known[k]);
            int over = known[k] && another_wanted(known, found, k);

            if (!wanted && (again || !over || !known[k]->sib1.plmn_count))
                continue;
            if (!read_sib1(look, centre_hz, &cells[k], &known[k]->heard, over,
                           &said))
                continue;
            taken |= over;
            if (wanted)
                known[k]->sib1 = said;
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
static int capture_fits(struct app *app, const struct nr_band *band) {
    char *why = app->nr.scan.problem;
    size_t cap = sizeof(app->nr.scan.problem);
    int rate = nr_rate_hz(band->spacing_khz);
    struct capture_sidecar said;

    if (capture_sidecar_read(app->options.file_path, &said) < 0) {
        snprintf(why, cap, "This capture's sidecar does not say what "
                           "its samples are.");
        return 0;
    }
    if (!nr_capture_rate_ok(said.sample_rate_hz,
                            app->applied.sample_rate_hz)) {
        snprintf(why, cap, "This capture is at %.3f MS/s and not %.2f. A scan "
                           "takes %.2f, or %.2f with --sample-rate %d for whose "
                           "the cells are.",
                 said.sample_rate_hz / 1e6, app->applied.sample_rate_hz / 1e6,
                 rate / 1e6, NR_WIDE_RATE_HZ / 1e6, NR_WIDE_RATE_HZ);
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
    if (!nr_scan_rate_ok(band, app->applied.sample_rate_hz)) {
        snprintf(why, cap, "5G takes %.2f MS/s, or %.2f to say whose the cells "
                           "are, and this capture is played at %.3f.",
                 nr_rate_hz(band->spacing_khz) / 1e6,
                 NR_WIDE_RATE_HZ / 1e6,
                 app->applied.sample_rate_hz / 1e6);
        return 0;
    }
    return capture_fits(app, band);
}

int nr_scan_can_start(const struct app *app, const struct nr_band *band) {
    double references[NR_SCAN_PER_TUNING];

    return app->receiver_mode
               ? receiver_reaches(app, band)
               : nr_scan_rate_ok(band, app->applied.sample_rate_hz) &&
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

/* Follow no cell. The look goes too: it is tens of megabytes. */
static void nr_watch_forget(struct app *app) {
    look_free(app->nr.look);
    app->nr.look = NULL;
    memset(&app->nr.watch, 0, sizeof(app->nr.watch));
}

static int begin(struct app *app, const struct nr_band *band,
                 int only_gscn) {
    struct nr_band_scan *scan = &app->nr.scan;

    if (nr_scan_running(app))
        return 0;
    memset(scan, 0, sizeof(*scan));
    nr_watch_forget(app);
    if (!in_reach(app, band))
        return -1;
    scan->look = look_make();
    if (!scan->look) {
        snprintf(scan->problem, sizeof(scan->problem), "Out of memory.");
        return -1;
    }
    scan->band = band;
    scan->only_gscn = scan->gscn = only_gscn;
    scan->tunings = only_gscn            ? NR_SCAN_ONLY_LOOKS
                    : app->receiver_mode ? nr_scan_tunings(band) : 1;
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

int nr_scan_begin(struct app *app, const struct nr_band *band) {
    return begin(app, band, 0);
}

int nr_scan_begin_at(struct app *app, const struct nr_band *band, int gscn) {
    return begin(app, band, gscn);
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
    uint32_t rate = (uint32_t)nr_rate_hz(scan->band->spacing_khz);

    if (scan->phase == NR_SCAN_SWEEP) {
        if (scan->tuning < scan->tunings)
            scan->centre_hz = scan->only_gscn
                                  ? nr_gscn_hz(scan->only_gscn)
                                  : nr_scan_centre_hz(scan->band, scan->tuning);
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
    if (scan->phase != NR_SCAN_SWEEP)
        scan->centre_hz = nr_gscn_hz(scan->gscn);
    if (tune(app, scan->centre_hz, rate) < 0)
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

    if (scan->phase == NR_SCAN_SWEEP && !scan->only_gscn)
        count = nr_scan_references(scan->band, centre, references);
    else
        references[0] = nr_gscn_hz(scan->gscn) - centre;
    found = look_search(scan->look, centre, references, count, &scan->list,
                        cells);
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

int nr_view_bands(const struct app *app, int out[NR_BANDS_MAX]) {
    const struct nr_band *band;
    int i, count = 0;

    for (i = 0; app->receiver_mode && (band = nr_band_at(i)); i++)
        if (receiver_reaches(app, band))
            out[count++] = band->band;
    return count;
}

const struct nr_band *nr_view_band(const struct app *app) {
    const struct nr_band *band = nr_band_for_number(app->nr.band);
    int i;

    if (band && app->receiver_mode)
        return band;
    /* A recording is of the band it is in. */
    for (i = 0; !app->receiver_mode && (band = nr_band_at(i)); i++)
        if (nr_scan_can_start(app, band))
            return band;
    return nr_band_for_number(NR_VIEW_BAND);
}

/* Go to the cell that is followed, and look at it from here on. */
static int watch_from_here(struct app *app) {
    struct nr_view *nr = &app->nr;
    uint32_t rate = (uint32_t)nr_rate_hz(nr->watch.spacing_khz);

    if (!nr->look && !(nr->look = look_make())) {
        snprintf(nr->scan.problem, sizeof(nr->scan.problem), "Out of memory.");
        return -1;
    }
    if (tune(app, nr_gscn_hz(nr->watch.gscn), rate) < 0)
        return -1;
    nr->look->tuned_hz = app->applied.frequency_hz;
    nr->look->tuned_rate_hz = app->applied.sample_rate_hz;
    nr->look->tuned_ppm = app->applied.ppm;
    nr->look->kept_from = acquisition_stream_position(&app->acq);
    nr->look->limit = monotonic_seconds() + LOOK_LIMIT_SECONDS;
    nr->next_look = 0.0;
    nr->elsewhere = nr->starved = 0;
    return 0;
}

int nr_show_cell(struct app *app, int entry) {
    const struct nr_scan_list *list = &app->nr.scan.list;
    struct nr_watch before = app->nr.watch;

    if (entry < 0 || entry >= list->count)
        return -1;
    nr_watch_follow(&app->nr.watch, &list->found[entry]);
    /* The scan has the receiver, and park() goes there after it. */
    if (nr_scan_running(app))
        return 0;
    debug_log_write("nr-watch", "pci %d at %.2f MHz", app->nr.watch.pci,
                    nr_gscn_hz(app->nr.watch.gscn) / 1e6);
    if (watch_from_here(app) == 0)
        return 0;
    app->nr.watch = before;
    return -1;
}

/*
 * Leave the receiver at the search's rate, on the cell that was followed or
 * else the strongest there is, or else in the band. It is what the waterfall
 * then shows. Where somebody else put it is where it stays, and only the wider
 * rate is taken back.
 */
static void park(struct app *app, const struct nr_band *band) {
    struct nr_band_scan *scan = &app->nr.scan;
    int best = nr_scan_strongest(&scan->list);
    int rate = nr_rate_hz(band->spacing_khz);
    double hz = app->applied.frequency_hz;

    if (scan->moved) {
        if (app->applied.sample_rate_hz == NR_WIDE_RATE_HZ)
            tune(app, hz, (uint32_t)rate);
        app->nr.elsewhere = 1;
        return;
    }
    /* One picked while the scan ran may not have been heard again. */
    if (!nr_scan_find(&scan->list, app->nr.watch.gscn, app->nr.watch.pci))
        nr_watch_forget(app);
    if (app->nr.watch.gscn) {
        watch_from_here(app);
        return;
    }
    if (best >= 0) {
        nr_show_cell(app, best);
        return;
    }
    if (!app->receiver_mode || !receiver_reaches(app, band))
        return;
    if (hz < nr_gscn_hz(band->gscn_low) || hz > nr_gscn_hz(band->gscn_high))
        hz = nr_scan_centre_hz(band, 0);
    tune(app, hz, (uint32_t)rate);
}

void enter_nr(struct app *app) {
    if (receiver_borrow(app, &app->nr.lease_token) < 0)
        return;
    app->nr.scan.moved = 0;
    park(app, nr_view_band(app));
}

void leave_nr(struct app *app) {
    nr_scan_stop(app);
    look_free(app->nr.look);
    app->nr.look = NULL;
    receiver_return(app, &app->nr.lease_token);
}

void nr_view_stop(struct app *app) {
    if (!nr_scan_running(app))
        return;
    nr_scan_stop(app);
    park(app, app->nr.scan.band);
}

/*
 * The newest 80 ms for a look at the followed cell, or 0 while they are not
 * there. The ring is left as it is, unlike a scan's: a signal picked off the
 * waterfall is taken from it.
 */
static int watch_take(struct app *app, struct nr_look *look) {
    uint64_t at = acquisition_stream_position(&app->acq);

    look_size(look, app->nr.watch.spacing_khz, app->applied.sample_rate_hz);
    if (at - look->kept_from >= ACQUISITION_BREAK_PAIRS)
        look->kept_from = at;
    if (at - look->kept_from < look->pairs ||
        !look_fill(app, look,
                   iq_ring_extract_snapshot(&app->acq.ring, 0.0,
                                            NR_SCAN_LOOK_SECONDS)))
        return 0;
    /* A break since the test above may be in what was just taken. */
    return acquisition_stream_position(&app->acq) - look->kept_from <
           ACQUISITION_BREAK_PAIRS;
}

/* What a look says of the followed cell, onto its run and its entry. */
static void watch_look(struct app *app, const struct nr_look *look) {
    struct nr_watch *watch = &app->nr.watch;
    double reference = nr_gscn_hz(watch->gscn) - app->applied.frequency_hz;
    size_t pairs = nr_scan_look_pairs(look->spacing_khz);
    struct nr_cell cells[CELLS_A_LOOK];
    struct nr_found_cell *known;
    int k, found = look_cells(look, app->applied.frequency_hz, &reference, 1,
                              &app->nr.scan.list, cells);

    for (k = 0; k < found && cells[k].pci != watch->pci; k++)
        ;
    if (k >= found) {
        nr_watch_missed(watch);
        return;
    }
    nr_broadcast_read(look->search_i, look->search_q, pairs, &cells[k]);
    nr_cell_measure(look->search_i, look->search_q, pairs,
                    app->device.full_scale, &cells[k], &watch->measure);
    nr_watch_heard(watch, &cells[k]);
    known = nr_scan_find(&app->nr.scan.list, watch->gscn, watch->pci);
    if (known && cells[k].reads) {
        known->cell.reads += cells[k].reads;
        known->cell.mib = cells[k].mib;
    }
}

/* One look at the followed cell when it is time for one. */
static void watch_step(struct app *app) {
    struct nr_view *nr = &app->nr;
    double now = monotonic_seconds();

    if (!nr->watch.gscn || !nr->look)
        return;
    /* A drift re-check brings it back by itself, and a reader who tuned away
       may come back. */
    if (app->applied.frequency_hz != nr->look->tuned_hz ||
        app->applied.sample_rate_hz != nr->look->tuned_rate_hz) {
        nr->elsewhere = 1;
        return;
    }
    if (nr->elsewhere) {
        nr->elsewhere = 0;
        nr->look->kept_from = acquisition_stream_position(&app->acq);
        nr->look->limit = now + LOOK_LIMIT_SECONDS;
    }
    /* A new correction moves the offset, so the run before it is of something
       else. */
    if (app->applied.ppm != nr->look->tuned_ppm) {
        nr_watch_restart(&nr->watch);
        nr->look->tuned_ppm = app->applied.ppm;
        nr->look->kept_from = acquisition_stream_position(&app->acq);
    }
    if (now < nr->next_look)
        return;
    if (!watch_take(app, nr->look)) {
        nr->starved = now > nr->look->limit;
        return;
    }
    watch_look(app, nr->look);
    nr->starved = 0;
    nr->next_look = now + WATCH_EVERY_SECONDS;
    nr->look->limit = nr->next_look + LOOK_LIMIT_SECONDS;
}

void update_nr(struct app *app, int ended) {
    if (!nr_scan_running(app)) {
        watch_step(app);
        return;
    }
    nr_scan_step(app, ended);
    if (!nr_scan_running(app))
        park(app, app->nr.scan.band);
}
