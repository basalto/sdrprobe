#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <string.h>

#include "model/nr_view_model.h"

/* Three whole scans took 25 to 30 s, asking again included. */
#define SCAN_SECONDS_A_TUNING 0.6

static void say_operators(const struct nr_found_cell *found, int scanning,
                          const struct nr_view_context *ctx,
                          struct nr_view_cell *out) {
    const struct nr_sib1_message *sib1 = &found->sib1;
    size_t cap = sizeof(out->operators), used = 0;
    int k;

    if (!found->cell.reads) {
        snprintf(out->operators, cap, "--");
        return;
    }
    switch (nr_scan_sib1_standing(found)) {
    case NR_SIB1_READ:
        out->operators_read = 1;
        for (k = 0; k < sib1->plmn_count && used < cap; k++)
            used += (size_t)snprintf(out->operators + used, cap - used,
                                     "%s%s-%s", k ? ", " : "",
                                     sib1->plmn[k].mcc, sib1->plmn[k].mnc);
        break;
    case NR_SIB1_ABSENT:
        snprintf(out->operators, cap, "the cell does not say");
        break;
    case NR_SIB1_UNREAD:
        snprintf(out->operators, cap, "not read in %d looks",
                 found->sib1_looks);
        break;
    case NR_SIB1_UNASKED:
        snprintf(out->operators, cap, "%s",
                 !ctx->can_ask_sib1
                     ? ctx->receiver_mode ? "the receiver samples too slowly"
                                          : "the recording is too narrow"
                     : scanning ? "still to be asked"
                                : "the scan ended first");
        break;
    }
}

static const char *say_broadcast(const struct nr_found_cell *found,
                                 int scanning) {
    switch (nr_scan_standing(found)) {
    case NR_CELL_READ:    return "read";
    case NR_CELL_UNREAD:  return "heard, not read";
    case NR_CELL_UNASKED: return scanning ? "still to be asked"
                                          : "the scan ended first";
    case NR_CELL_GONE:    break;
    }
    return "not heard again";
}

/* Whether `a` goes above `b`. */
static int goes_first(const struct nr_view_cell *a,
                      const struct nr_view_cell *b) {
    return a->hz != b->hz ? a->hz < b->hz : a->pss > b->pss;
}

static void list_cells(const struct nr_band_scan *scan,
                       const struct nr_view_context *ctx,
                       struct nr_view_model *out) {
    int i, k;

    for (i = 0; i < scan->list.count && i < NR_SCAN_MAX_FOUND; i++) {
        const struct nr_found_cell *found = &scan->list.found[i];
        struct nr_view_cell cell;

        memset(&cell, 0, sizeof(cell));
        cell.hz = nr_gscn_hz(found->gscn);
        cell.pci = found->cell.pci;
        cell.pss = (double)found->cell.pss;
        cell.sss = (double)found->cell.sss;
        snprintf(cell.broadcast, sizeof(cell.broadcast), "%s",
                 say_broadcast(found, out->scanning));
        say_operators(found, out->scanning, ctx, &cell);
        for (k = out->cell_count++;
             k > 0 && goes_first(&cell, &out->cell[k - 1]); k--)
            out->cell[k] = out->cell[k - 1];
        out->cell[k] = cell;
    }
}

/* One mark for each frequency near the tuning, naming its strongest cells and
   counting the others. */
static void mark_cells(double centre_hz, struct nr_view_model *out) {
    double reach = (NR_SCAN_EACH_SIDE + 0.5) * NR_RASTER_HZ;
    int i, on = 0;

    for (i = 0; i < out->cell_count; i++) {
        const struct nr_view_cell *cell = &out->cell[i];
        struct nr_view_mark *mark;
        size_t used;

        if (cell->hz < centre_hz - reach || cell->hz > centre_hz + reach)
            continue;
        if (!out->mark_count ||
            out->mark[out->mark_count - 1].hz != cell->hz) {
            if (out->mark_count >= NR_VIEW_MODEL_MARKS)
                return;
            mark = &out->mark[out->mark_count++];
            mark->hz = cell->hz;
            snprintf(mark->label, sizeof(mark->label), "PCI %d", cell->pci);
            on = 1;
            continue;
        }
        mark = &out->mark[out->mark_count - 1];
        used = strlen(mark->label);
        on++;
        if (on <= 4)
            snprintf(mark->label + used, sizeof(mark->label) - used, ", %d",
                     cell->pci);
        else if (on == 5)
            snprintf(mark->label + used, sizeof(mark->label) - used,
                     " and more");
    }
}

static void say_note(const struct nr_band_scan *scan,
                     const struct nr_view_context *ctx,
                     struct nr_view_model *out) {
    char *note = out->note;
    size_t cap = sizeof(out->note);
    double at = nr_gscn_hz(scan->gscn) / 1e6;
    int count = scan->list.count;

    switch (scan->phase) {
    case NR_SCAN_SWEEP:
        if (!ctx->receiver_mode)
            snprintf(note, cap, "Looking at the recording's one tuning");
        else
            snprintf(note, cap, "%.2f MHz   %d of %d   %d found", at,
                     scan->tuning < scan->tunings ? scan->tuning + 1
                                                  : scan->tunings,
                     scan->tunings, count);
        return;
    case NR_SCAN_CONFIRM:
        snprintf(note, cap, "Asking again at %.2f MHz about what has not been "
                            "read", at);
        return;
    case NR_SCAN_WHOSE:
        snprintf(note, cap, "Asking whose the cells at %.2f MHz are", at);
        return;
    case NR_SCAN_IDLE:
        break;
    }
    if (scan->problem[0]) {
        out->ended_badly = 1;
        snprintf(note, cap, "%s", scan->problem);
    } else if (!ctx->can_start && ctx->receiver_mode) {
        nr_scan_say_unreachable(ctx->band, note, cap);
    } else if (!ctx->can_start) {
        snprintf(note, cap, "5G band %d is %.0f to %.0f MHz, and a recording "
                            "of it has to be at %.2f MS/s or twice that.",
                 out->band, out->lower_hz / 1e6, out->upper_hz / 1e6,
                 NR_SAMPLE_RATE_HZ / 1e6);
    } else if (!scan->band) {
        if (ctx->receiver_mode)
            snprintf(note, cap, "Press Scan: %d tunings, about %.0f s.",
                     nr_scan_tunings(ctx->band),
                     nr_scan_tunings(ctx->band) * SCAN_SECONDS_A_TUNING);
        else
            snprintf(note, cap, "Press Scan. A recording holds one tuning, so "
                                "only that is looked at.");
    } else {
        snprintf(note, cap, "%s%d cell%s found, %d not heard again",
                 scan->stopped ? "Stopped. " : "", count, count == 1 ? "" : "s",
                 scan->list.dropped);
    }
}

void nr_view_model_build(const struct nr_band_scan *scan,
                         const struct nr_view_context *ctx,
                         struct nr_view_model *out) {
    memset(out, 0, sizeof(*out));
    out->band = ctx->band->band;
    out->lower_hz = nr_gscn_hz(ctx->band->gscn_low);
    out->upper_hz = nr_gscn_hz(ctx->band->gscn_high);
    out->can_start = ctx->can_start;
    out->scanning = scan->phase != NR_SCAN_IDLE;
    list_cells(scan, ctx, out);
    mark_cells(ctx->centre_hz, out);
    say_note(scan, ctx, out);
}
