#define _POSIX_C_SOURCE 200809L

#include <inttypes.h>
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
                                     "%s%s-%s%s", k ? ", " : "",
                                     sib1->plmn[k].mcc, sib1->plmn[k].mnc,
                                     sib1->plmn[k].reserved ? " (reserved)"
                                                            : "");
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
                 !nr_sib1_readable(&found->cell)
                     ? "sent at a spacing not read"
                 : !ctx->can_ask_sib1
                     ? ctx->receiver_mode ? "the receiver samples too slowly"
                                          : "the recording is too narrow"
                     : scanning ? "still to be asked"
                                : "the scan ended first");
        break;
    }
}

/* `each` is a value for each of `count` networks: one if they are all the same,
   and otherwise all of them in the networks' order. */
static void say_each(char each[][12], int count, char *out, size_t cap) {
    size_t used = 0;
    int same = 1, k;

    for (k = 1; k < count; k++)
        same &= !strcmp(each[k], each[0]);
    for (k = 0; k < (same ? 1 : count) && used < cap; k++)
        used += (size_t)snprintf(out + used, cap - used, "%s%s",
                                 k ? ", " : "", each[k]);
}

/* The cell's place in its networks. They may each have their own. */
static void say_place(const struct nr_sib1_message *sib1,
                      struct nr_view_cell *out) {
    char areas[NR_PLMN_MAX][12] = { "--" };
    char identities[NR_PLMN_MAX][12] = { "--" };
    int count = sib1->plmn_count, k;

    for (k = 0; k < count; k++) {
        if (sib1->plmn[k].tracking_area < 0)
            snprintf(areas[k], sizeof(areas[k]), "none");
        else
            snprintf(areas[k], sizeof(areas[k]), "%d",
                     sib1->plmn[k].tracking_area);
        snprintf(identities[k], sizeof(identities[k]), "%" PRIu64,
                 sib1->plmn[k].cell_identity);
    }
    say_each(areas, count, out->tracking_areas, sizeof(out->tracking_areas));
    say_each(identities, count, out->cell_identities,
             sizeof(out->cell_identities));
}

/*
 * Whether this block points to a SIB1, from the offset its broadcast gives. An
 * offset over 23 is no offset: it says there is none here, and sometimes where
 * there is one (38.213 sections 4.1 and 13).
 */
static void say_sib1(const struct nr_found_cell *found,
                     struct nr_view_cell *out) {
    const struct nr_mib *mib = &found->cell.mib;
    char *says = out->sib1_says;
    size_t cap = sizeof(out->sib1_says);
    int k = mib->subcarrier_offset, from, to;

    if (!found->cell.reads) {
        snprintf(says, cap, "Whether it has a SIB1 is in its broadcast, which "
                            "has not been read.");
        return;
    }
    if (nr_mib_has_sib1(mib)) {
        snprintf(says, cap, "This block points to a SIB1: its subcarrier "
                            "offset is %d, and %d or less does.", k,
                 NR_MIB_LAST_OFFSET);
        return;
    }
    switch (nr_mib_near(mib, &from, &to)) {
    case NR_NEAR_AT:
        snprintf(says, cap, "This block has no SIB1: its subcarrier offset is "
                            "%d. It says that one is at %.2f MHz.", k,
                 nr_gscn_hz(found->gscn + from) / 1e6);
        return;
    case NR_NEAR_NONE:
        snprintf(says, cap, "This block has no SIB1: its subcarrier offset is "
                            "%d. It says that none is between %.2f and "
                            "%.2f MHz either.",
                 k, nr_gscn_hz(found->gscn + from) / 1e6,
                 nr_gscn_hz(found->gscn + to) / 1e6);
        return;
    case NR_NEAR_UNSAID:
        break;
    }
    snprintf(says, cap, "This block has no SIB1: its subcarrier offset is %d. "
                        "It does not say where there is one.", k);
}

#define FACT(which) out->fact[which], sizeof(out->fact[which])

static void say_facts(const struct nr_found_cell *found,
                      struct nr_view_cell *out) {
    const struct nr_cell *cell = &found->cell;
    const struct nr_mib *mib = &cell->mib;
    int k;

    for (k = 0; k < NR_FACT_COUNT; k++)
        snprintf(FACT(k), "--");
    snprintf(FACT(NR_FACT_SEQUENCES), "%d and %d", cell->pci / 3,
             cell->pci % 3);
    snprintf(FACT(NR_FACT_NEXT_SSS), "%.2f", (double)cell->sss_next);
    snprintf(FACT(NR_FACT_FREQUENCY_OFFSET), "%+.1f kHz",
             cell->offset_hz / 1e3);
    if (found->sib1.plmn_count && found->sib1.band)
        snprintf(FACT(NR_FACT_BAND), "%d", found->sib1.band);
    snprintf(FACT(NR_FACT_READS), "%d", cell->reads);
    if (!cell->reads)
        return;
    snprintf(FACT(NR_FACT_BARRED), "%s", mib->barred ? "yes" : "no");
    snprintf(FACT(NR_FACT_NEIGHBOURS), "%s",
             mib->same_frequency_allowed ? "allowed" : "not allowed");
    snprintf(FACT(NR_FACT_FRAME), "%d, %s half", mib->frame_number,
             mib->second_half ? "second" : "first");
    snprintf(FACT(NR_FACT_BLOCK_INDEX), "%d", mib->block_index);
    if (!nr_mib_has_sib1(mib)) {
        /* What the other fields would say is where it is. */
        snprintf(FACT(NR_FACT_SIB1), "none");
        snprintf(FACT(NR_FACT_BLOCK_OFFSET), "%d: no SIB1 here",
                 mib->subcarrier_offset);
        return;
    }
    snprintf(FACT(NR_FACT_SIB1), "sent");
    snprintf(FACT(NR_FACT_BLOCK_OFFSET), "%d x 15 kHz",
             mib->subcarrier_offset);
    snprintf(FACT(NR_FACT_SIB1_CHANNEL), "%d kHz, DMRS symbol %d",
             mib->common_spacing_khz, mib->first_dmrs_symbol);
    snprintf(FACT(NR_FACT_SIB1_CONTROL), "set %d, search %d",
             mib->control_set, mib->search_space);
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

static void list_cells(const struct nr_scan_session *scan,
                       const struct nr_watch *watch,
                       const struct nr_view_context *ctx,
                       struct nr_view_model *out) {
    int i, k;

    for (i = 0; i < scan->list.count && i < NR_SCAN_MAX_FOUND; i++) {
        const struct nr_found_cell *found = &scan->list.found[i];
        struct nr_view_cell cell;

        memset(&cell, 0, sizeof(cell));
        cell.entry = i;
        cell.watched = !out->scanning && watch->gscn == found->gscn &&
                       watch->pci == found->cell.pci;
        cell.hz = nr_gscn_hz(found->gscn);
        cell.pci = found->cell.pci;
        cell.pss = (double)found->cell.pss;
        cell.sss = (double)found->cell.sss;
        snprintf(cell.broadcast, sizeof(cell.broadcast), "%s",
                 say_broadcast(found, out->scanning));
        say_operators(found, out->scanning, ctx, &cell);
        say_place(&found->sib1, &cell);
        say_sib1(found, &cell);
        say_facts(found, &cell);
        if (found->sib1.plmn_count)
            si_list_build(&found->sib1.schedule, 1, &cell.blocks);
        else if (found->cell.reads && !nr_mib_has_sib1(&found->cell.mib))
            snprintf(cell.blocks.note, sizeof(cell.blocks.note),
                     "The list is in SIB1, which this block does not have.");
        else
            si_list_unread(&cell.blocks);
        for (k = out->cell_count++;
             k > 0 && goes_first(&cell, &out->cell[k - 1]); k--)
            out->cell[k] = out->cell[k - 1];
        out->cell[k] = cell;
    }
}

/* One mark for each frequency near the tuning, naming its strongest cells and
   counting the others. */
static void mark_cells(double centre_hz, double reach,
                       struct nr_view_model *out) {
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

static void say_note(const struct nr_scan_session *scan,
                     const struct nr_view_context *ctx,
                     struct nr_view_model *out) {
    char *note = out->note;
    size_t cap = sizeof(out->note);
    double at = scan->centre_hz / 1e6;
    int count = scan->list.count;

    switch (scan->phase) {
    case NR_SCAN_SWEEP:
        if (!ctx->receiver_mode)
            snprintf(note, cap, "Looking at the recording's one tuning");
        else
            snprintf(note, cap, "%.2f MHz%s   %d of %d   %d found", at,
                     scan->only_gscn ? " alone" : "",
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
                            "of it has to be at %.2f MS/s, or %.2f to say "
                            "whose the cells are.",
                 out->band, out->lower_hz / 1e6, out->upper_hz / 1e6,
                 nr_rate_hz(ctx->band->spacing_khz) / 1e6,
                 NR_WIDE_RATE_HZ / 1e6);
    } else if (!scan->band ||
               (ctx->receiver_mode && scan->band->band != ctx->band->band)) {
        if (ctx->receiver_mode)
            snprintf(note, cap, "Press Scan: %d tunings, about %.0f s.%s",
                     nr_scan_tunings(ctx->band),
                     nr_scan_tunings(ctx->band) * SCAN_SECONDS_A_TUNING,
                     count ? " The cells below are the last scan's." : "");
        else
            snprintf(note, cap, "Press Scan. A recording holds one tuning, so "
                                "only that is looked at.");
    } else {
        char where[32] = "";

        if (scan->only_gscn)
            snprintf(where, sizeof(where), "Only %.2f MHz: ",
                     nr_gscn_hz(scan->only_gscn) / 1e6);
        snprintf(note, cap, "%s%s%d cell%s found, %d not heard again",
                 scan->stopped ? "Stopped. " : "", where, count,
                 count == 1 ? "" : "s", scan->list.dropped);
    }
}

/* A cell's blocks arrive at levels of their own, so which one a number is of
   matters. */
static void say_heard(const struct nr_watch *watch, char *note, size_t cap) {
    int used = snprintf(note, cap, "Heard in %d of %d looks%s.", watch->heard,
                        watch->looks,
                        watch->here ? "" : ", and not in the last");

    if (watch->heard)
        snprintf(note + used, cap - (size_t)used,
                 " Now is of its block %d, and the rest is of every block "
                 "heard.", watch->block);
}

/* The cell the receiver is on, by the numbers. */
static void say_watch(const struct nr_watch *watch,
                      const struct nr_view_context *ctx,
                      struct nr_view_model *out) {
    static const struct { const char *name, *format; } lines[] = {
        { "Freq offset kHz", "%+.2f" }, { "PSS", "%.2f" }, { "SSS", "%.2f" },
        { "Level dBFS", "%.1f" }, { "Signal to noise dB", "%.1f" },
        { "Broadcasts read %", "%.0f" }
    };
    char *note = out->watch_note;
    size_t cap = sizeof(out->watch_note);
    int k;

    for (k = 0; k < NR_STAT_COUNT; k++) {
        struct nr_view_measure *m = &out->measure[k];
        const struct lte_stat *stat = &watch->stat[k];
        const char *format = lines[k].format;

        m->name = lines[k].name;
        if (!stat->count) {
            snprintf(m->now, sizeof(m->now), "--");
            snprintf(m->min, sizeof(m->min), "--");
            snprintf(m->mean, sizeof(m->mean), "--");
            snprintf(m->max, sizeof(m->max), "--");
            continue;
        }
        if (nr_watch_has(watch, (enum nr_watch_stat)k))
            snprintf(m->now, sizeof(m->now), format, (double)watch->now[k]);
        else
            snprintf(m->now, sizeof(m->now), "--");
        snprintf(m->min, sizeof(m->min), format, (double)stat->min);
        snprintf(m->mean, sizeof(m->mean), format,
                 (double)lte_stat_mean(stat));
        snprintf(m->max, sizeof(m->max), format, (double)stat->max);
    }
    out->chart = watch->measure;
    if (out->scanning)
        snprintf(note, cap, watch->gscn
                                ? "PCI %d is measured when the scan is over."
                                : "The strongest cell is measured when the "
                                  "scan is over.", watch->pci);
    else if (!watch->gscn)
        snprintf(note, cap, out->cell_count
                                ? "Pick a cell to measure it."
                                : "A scan's strongest cell is measured here.");
    else if (ctx->elsewhere)
        snprintf(note, cap, "Not measured: the receiver is tuned elsewhere. "
                            "Pick the cell to go back.");
    else if (ctx->starved)
        snprintf(note, cap, "Not measured: no unbroken %.0f ms has come.",
                 NR_SCAN_LOOK_SECONDS * 1e3);
    else if (!watch->looks)
        snprintf(note, cap, "Waiting for samples.");
    else
        say_heard(watch, note, cap);
    /* The panel may be on a row that is not the one measured. */
    if (!out->scanning && watch->gscn)
        snprintf(out->other_note, sizeof(out->other_note),
                 "Not measured: the receiver is set to PCI %d at %.2f MHz.",
                 watch->pci, nr_gscn_hz(watch->gscn) / 1e6);
    else
        snprintf(out->other_note, sizeof(out->other_note), "%s", note);
}

void nr_view_model_build(const struct nr_scan_session *scan,
                         const struct nr_watch *watch,
                         const struct nr_view_context *ctx,
                         struct nr_view_model *out) {
    int k;

    memset(out, 0, sizeof(*out));
    for (k = 0; k < ctx->band_count && k < NR_BANDS_MAX; k++)
        out->bands[out->band_count++] = ctx->bands[k];
    out->band = ctx->band->band;
    out->lower_hz = nr_gscn_hz(ctx->band->gscn_low);
    out->upper_hz = nr_gscn_hz(ctx->band->gscn_high);
    out->can_start = ctx->can_start;
    out->scanning = scan->phase != NR_SCAN_IDLE;
    list_cells(scan, watch, ctx, out);
    /* As far out as the scan that found them looked. */
    mark_cells(ctx->centre_hz,
               nr_scan_reach_hz(scan->band ? scan->band : ctx->band), out);
    say_note(scan, ctx, out);
    say_watch(watch, ctx, out);
}
