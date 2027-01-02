#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <string.h>

#include "model/lte_view_model.h"
#include "core/hertz.h"
#include "runtime/app.h"
#include "runtime/runtime.h"

/*
 * The LTE screen's identity, statistics, broadcast and findings, gathered
 * once.
 *
 * In `runtime/` and not beside the model it fills: a builder reads the
 * application's state and a contract may not (ADR-0028).
 */

static void say_nr(const struct lte_says_nr *nr,
                   const struct lte_sib1_message *who,
                   const struct lte_view_context *ctx,
                   struct lte_view_nr *out) {
    int i;

    lte_nr_offer(nr, who, out->offer, sizeof(out->offer));
    out->no_list = lte_nr_no_list(nr);
    out->count = nr->list_state == LTE_SI_READ ? nr->sib24.count : 0;
    for (i = 0; i < out->count; i++) {
        const struct lte_nr_frequency *f = &nr->sib24.frequency[i];

        out->frequency[i].hz = f->hz;
        lte_nr_label(f, out->frequency[i].label,
                     sizeof(out->frequency[i].label));
        out->frequency[i].refused =
            nr_frequency_refused(f->hz, f->spacing_khz, ctx->receiver_mode,
                                 ctx->nr_bands, ctx->nr_band_count);
    }
}

/* A row of the scan's list, and whose cell it is or why that is not known. */
static void say_found(const struct lte_found_cell *cell,
                      const struct lte_scan_session *scan,
                      const struct lte_view_context *ctx,
                      struct lte_view_found *out) {
    const char *why = "--";

    out->earfcn = cell->earfcn;
    out->frequency_hz = cell->frequency_hz;
    out->pci = cell->pci;
    out->pss = cell->pss;
    out->sss_margin = cell->sss_margin;
    snprintf(out->tracking_area, sizeof(out->tracking_area), "--");
    snprintf(out->cell_identity, sizeof(out->cell_identity), "--");
    say_nr(&cell->nr, &cell->sib1, ctx, &out->nr);
    switch (cell->whose) {
    case LTE_WHOSE_READ:
        out->operators_read = 1;
        lte_sib1_operators(&cell->sib1, "", "-", out->operators,
                           sizeof(out->operators));
        snprintf(out->tracking_area, sizeof(out->tracking_area), "%d",
                 cell->sib1.tracking_area);
        snprintf(out->cell_identity, sizeof(out->cell_identity), "%u",
                 (unsigned int)cell->sib1.cell_identity);
        return;
    case LTE_WHOSE_UNASKED:
        /* A calibration's scan asks nobody. */
        if (scan->purpose == LTE_SCAN_FOR_OPERATORS)
            why = lte_scan_session_running(scan) ? "still to be asked"
                                                 : "not asked";
        break;
    case LTE_WHOSE_NO_BROADCAST: why = "its broadcast did not read"; break;
    case LTE_WHOSE_UNREAD:       why = "SIB1 did not read"; break;
    case LTE_WHOSE_OUT_OF_REACH: why = "the receiver samples too slowly"; break;
    case LTE_WHOSE_REFUSED:      why = "the receiver would not move"; break;
    }
    snprintf(out->operators, sizeof(out->operators), "%s", why);
}

static void say_here(const struct lte_view *lte, hertz centre_hz,
                     struct lte_view_model *out) {
    const struct lte_session *s = &lte->session;
    int i;

    /* The session keeps its list until it hears another carrier, and a scan
       feeds it nothing. */
    out->here_count = 0;
    if (lte_scan_session_running(&lte->scan) ||
        !lte_same_carrier(s->carrier_hz, centre_hz))
        return;
    out->here_count = s->carrier_count;
    for (i = 0; i < s->carrier_count; i++) {
        struct lte_view_here *here = &out->here[i];
        const struct lte_sib1_cell *asked =
            lte_sib1_session_on_carrier(&lte->sib1, centre_hz)
                ? lte_sib1_session_cell(&lte->sib1, s->carrier[i].pci) : NULL;

        here->pci = s->carrier[i].pci;
        here->shown = s->cell_valid && s->cell.pci == here->pci;
        here->picked = s->have_picked && s->picked_pci == here->pci;
        if (asked && asked->outcome == LTE_SIB1_ANSWERED)
            lte_sib1_operators(&asked->message, "", "-", here->operators,
                               sizeof(here->operators));
    }
}

void lte_view_model_build(const struct lte_view *lte,
                          const struct lte_view_context *ctx,
                          struct lte_view_model *out) {
    const struct lte_session *s = &lte->session;
    const struct lte_scan_session *scan = &lte->scan;
    int scanning = lte_scan_session_running(scan);
    hertz centre_hz = ctx->centre_hz;
    int i;

    memset(out, 0, sizeof(*out));

    out->earfcn = lte->earfcn;
    out->centre_hz = (double)centre_hz;
    out->band = ctx->band_number;
    out->band_count = ctx->band_count;
    memcpy(out->bands, ctx->bands, sizeof(out->bands));
    out->tuned_band = ctx->tuned_band;
    snprintf(out->tuned_band_name, sizeof(out->tuned_band_name), "%s",
             ctx->tuned_band_name ? ctx->tuned_band_name : "unknown");
    out->on_grid = ctx->on_grid;

    out->blocks_seen = s->blocks_seen;
    out->cells_found = s->cells_found;
    out->mibs_decoded = s->mibs_decoded;
    out->mibs_confirmed = s->mibs_confirmed;
    snprintf(out->status, sizeof(out->status), "%s", s->status);
    /*
     * A cell is being found and none of its broadcasts confirmed. It reads
     * `cells_found` rather than `blocks_seen` because a block is only an
     * opportunity: the fault worth colouring is a cell that is there and
     * will not give up a message, not a channel nobody has heard anything
     * on.
     */
    out->funnel_warn = s->cells_found > 0 && s->mibs_confirmed == 0;

    /*
     * The identity, and nothing under it unless there is one. A cell's
     * fields left standing after the search stopped finding it would put
     * last block's PCI under this block's heading.
     */
    out->cell_valid = s->cell_valid;
    if (s->cell_valid) {
        const struct lte_cell *c = &s->cell;

        out->pci = c->pci;
        out->n_id_1 = c->n_id_1;
        out->n_id_2 = c->n_id_2;
        out->extended_cp = c->extended_cp;
        out->subframe_sample = (int)c->subframe0_start;
        out->second_half = c->half_frame;
        /*
         * Parts per million, which is the figure that transfers: it is a
         * property of the receiver's *crystal* rather than of this carrier,
         * so it compares with what a GSM calibration measured on another
         * band. The hertz are in the statistics table.
         */
        out->crystal_ppm = centre_hz > 0
            ? c->frequency_offset_hz * 1e6 / (double)centre_hz : 0.0;
        out->crystal_subcarriers = c->integer_offset;
        out->cell_age_seconds = ctx->now - s->cell_time;
        snprintf(out->marker_label, sizeof(out->marker_label), "PCI %d",
                 c->pci);
        /* Where the mark sits: the tuning plus the cell's own offset. */
        out->marker_hz = (double)centre_hz + c->frequency_offset_hz;
    }

    if (s->cell_valid && s->have_over)
        snprintf(out->cell_under, sizeof(out->cell_under),
                 "Measured with cell %d taken out.", s->over_pci);
    say_here(lte, centre_hz, out);

    out->stats_valid = s->stats.valid;
    if (s->stats.valid)
        out->stats = s->stats;

    /* Only under the cell it belongs to: on a crowded carrier the last block
       may have named another. */
    out->mib_valid = s->mib_valid && s->mib_pci == s->cell.pci;
    if (out->mib_valid) {
        const struct lte_mib *m = &s->mib;

        out->bandwidth_rb = m->bandwidth_prb;
        out->bandwidth_mhz = lte_mib_occupied_hz(m->bandwidth_prb)
                             / 1e6;
        /* One wording, chosen here: the duration and the resource allocation
           are one sentence, and a browser that assembled its own would be a
           second decider about the same two fields. */
        {
            /* Guarded: `lte_phich_resource_name()` returns NULL outside the
               four the two-bit field can encode, and `%s` on a NULL is
               undefined however obligingly this libc prints "(null)". A MIB
               whose parity passed cannot be outside them; a builder handed
               anything at all can. */
            const char *res = lte_phich_resource_name(m->phich_resource_sixths);

            snprintf(out->phich, sizeof(out->phich), "%s, %s",
                     m->phich_extended ? "extended" : "normal",
                     res ? res : "?");
        }
        out->frame_number = m->system_frame_number;
        out->quarter = m->quarter;
        out->antenna_ports = m->antenna_ports;
        out->mib_age_seconds = ctx->now - s->mib_time;
    }

    /*
     * Whose cell it is. The session answers for the last cell it was shown,
     * and three things can leave that behind what is on this screen: a scan
     * or a pick that cleared the cell, another identity, another tuning.
     */
    {
        const struct lte_sib1_cell *cell = lte_sib1_session_current(&lte->sib1);

        snprintf(out->nr.offer, sizeof(out->nr.offer), "--");
        out->nr.no_list = "--";
        si_list_unread(&out->blocks);
        if (!cell && s->cell_valid && s->cell.extended_cp)
            lte_sib1_session_status(&lte->sib1, out->sib1_note,
                                    sizeof(out->sib1_note));
        if (cell && s->cell_valid && cell->cell.pci == s->cell.pci &&
            lte_sib1_session_on_carrier(&lte->sib1, centre_hz)) {
            const struct lte_sib1_message *said = &cell->message;

            out->sib1_reading = lte_sib1_session_borrowing(&lte->sib1);
            /* A source too narrow for the cell stays too narrow. */
            out->sib1_can_read_again =
                !lte_sib1_cell_open(cell) &&
                cell->outcome != LTE_SIB1_OUT_OF_REACH;
            lte_sib1_session_status(&lte->sib1, out->sib1_note,
                                    sizeof(out->sib1_note));
            out->sib1_valid = cell->outcome == LTE_SIB1_ANSWERED;
            if (out->sib1_valid) {
                lte_sib1_operators(said, "", " / ", out->operators,
                                   sizeof(out->operators));
                out->tracking_area = said->tracking_area;
                out->lte_cell_identity = said->cell_identity;
                out->barred = said->barred;
                out->sib1_band = said->band;
                say_nr(&cell->nr, said, ctx, &out->nr);
                si_list_build(&said->schedule, 0, &out->blocks);
            }
        }
    }

    /*
     * The sentences, already chosen. `lte_findings_from()` is the one decider,
     * so the headless report and a browser cannot word the same numbers
     * differently -- and one of its lines is a refusal, which is exactly the
     * kind of thing a second implementation would quietly drop.
     */
    lte_findings_from(&s->stats, (double)centre_hz, &out->findings);

    out->scanning = scanning;
    out->confirming = scan->phase == LTE_SCAN_CONFIRM;
    out->receiver_scan_possible = ctx->receiver_mode;
    out->found_count = scan->found_count;
    if (out->found_count > LTE_VIEW_MODEL_FOUND)
        out->found_count = LTE_VIEW_MODEL_FOUND;
    if (out->found_count < 0)
        out->found_count = 0;
    for (i = 0; i < out->found_count; i++)
        say_found(&scan->found[i], scan, ctx, &out->found[i]);
    out->scan_selected = (scan->selected >= 0 && scan->selected < out->found_count)
                             ? scan->selected : -1;

    /*
     * How far along the pass is. The confirmation pass gets its own line
     * because the sweep's would sit at 100% and stop moving, which reads as
     * a scan that has hung rather than one spending its most useful four
     * seconds. So does the pass that asks whose each cell is.
     */
    if (scan->phase == LTE_SCAN_WHOSE)
        snprintf(out->scan_progress, sizeof(out->scan_progress),
                 "asking whose each cell is: %d of %d",
                 scan->entry + 1, scan->found_count);
    else if (scan->phase == LTE_SCAN_CONFIRM)
        snprintf(out->scan_progress, sizeof(out->scan_progress),
                 "confirming %d of %d   %d dropped",
                 scan->entry + scan->confirm_dropped + 1,
                 scan->confirm_total, scan->confirm_dropped);
    else if (scanning && ctx->band_number)
        snprintf(out->scan_progress, sizeof(out->scan_progress),
                 "%.1f MHz   %d of %d   %.0f%%",
                 ctx->scan_candidate_hz / 1e6, scan->candidate + 1,
                 scan->total,
                 scan->total > 0 ? 100.0 * scan->candidate / scan->total
                                 : 0.0);

    /* What a scan would cost, while one could be started. Silent during a
       scan, because the progress line is saying where it is. */
    if (ctx->band_number && !scanning && ctx->scan_channels > 0)
        snprintf(out->scan_cost, sizeof(out->scan_cost),
                 "%d channels; about %.0f s for the first pass, %.0f s for "
                 "all of them", ctx->scan_channels,
                 ctx->scan_first_pass_seconds, ctx->scan_all_seconds);

    /* A scan that could not go on says so beside what it had found. And why the
       table is empty, when it is: four reasons, and they are not the same
       answer. */
    if (scan->problem[0]) {
        snprintf(out->scan_note, sizeof(out->scan_note), "%s", scan->problem);
    } else if (scan->found_count == 0) {
        const char *note;

        if (scanning)
            note = "Looking...";
        else if (scan->confirm_dropped > 0)
            note = "Nothing held up: every candidate failed its second look.";
        else if (!ctx->receiver_mode)
            note = "A scan needs a live receiver; a capture holds one tuning.";
        else
            note = "Press Scan band.";
        snprintf(out->scan_note, sizeof(out->scan_note), "%s", note);
    }

    /*
     * The analysis charts: the cell-search trace and the port coherence,
     * copied out for the browser. The counts say how much of each fixed array
     * is meaningful; the arrays themselves are small enough to carry whole.
     */
    out->trace_valid = lte->trace.valid;
    if (lte->trace.valid) {
        const struct lte_trace *t = &lte->trace;

        out->profile_count = t->profile_count;
        memcpy(out->profile, t->profile, sizeof(out->profile));
        out->candidate_count = t->candidate_count;
        out->candidate_best = t->candidate_best;
        memcpy(out->candidate, t->candidate, sizeof(out->candidate));
        out->channel_count = t->channel_count;
        memcpy(out->channel_db, t->channel_db, sizeof(out->channel_db));
        out->element_count = t->element_count;
        memcpy(out->element_i, t->element_i, sizeof(out->element_i));
        memcpy(out->element_q, t->element_q, sizeof(out->element_q));
    }
    out->port_coherence_valid = lte->session.measured.ports_valid;
    if (lte->session.measured.ports_valid) {
        out->port_count = LTE_PORT_COUNT;
        memcpy(out->port_coherence, lte->session.measured.coherence,
               sizeof(out->port_coherence));
    }
}
