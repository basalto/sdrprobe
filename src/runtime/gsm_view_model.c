#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "model/gsm_view_model.h"
#include "runtime/app.h"
#include "tech/scan_plan.h"

/*
 * The GSM screen's sentences and numbers, decided once.
 *
 * In `runtime/` and not beside the model it fills, because a builder reads
 * the application's state and a contract may not (ADR-0028). The same split
 * the other four view models have.
 */

/*
 * Which of four things the SCH line says.
 *
 * The precedence matters: a recording in progress replaces the readout
 * entirely, which is why it sits above "searching" rather than beside it.
 * Nothing is said at all until a channel has been chosen and any scan has
 * finished -- the chart underneath is the scan's while it runs.
 */
static enum gsm_sch_reading sch_reading(const struct gsm_view *gsm,
                                        const struct band_scan *scan,
                                        int recording, int receiver_mode) {
    if (gsm->selected_arfcn <= 0 || scan->walk.running)
        return GSM_SCH_IDLE;
    if (gsm->session.sch_valid)
        return GSM_SCH_DECODED;
    if (recording)
        return GSM_SCH_RECORDING;
    if (receiver_mode)
        return GSM_SCH_SEARCHING;
    return GSM_SCH_IDLE;
}

/*
 * And which of three the BCCH line says.
 *
 * `MISSED` is the interesting one and it is not "no message": the broadcast
 * channel occupies frames 2 to 5 of the 51-multiframe, so only the SCH at
 * frame 1 is followed by one. Four SCH decodes in five have nothing due and
 * nothing wrong; the fifth is a block that should have survived and did not.
 * A reader shown "waiting" for both would have no way to tell a weak signal
 * from an ordinary multiframe position.
 */
static enum gsm_bcch_reading bcch_reading(const struct gsm_view *gsm) {
    if (!gsm->session.sch_valid)
        return GSM_BCCH_NONE;
    if (gsm->session.cell.blocks > 0)
        return GSM_BCCH_READ;
    if (gsm->session.sch.frame_number % 51 == 1)
        return GSM_BCCH_MISSED;
    return GSM_BCCH_WAITING;
}

static int compare_float(const void *a, const void *b) {
    float x = *(const float *)a, y = *(const float *)b;

    return (x > y) - (x < y);
}

/*
 * Scaled by a high percentile, not by the largest sample. The largest would
 * sit on the edge of the box every frame and squeeze everything else inward by
 * however extreme it happened to be; on a real burst it runs from 1.04 to 3.5
 * times the median. Outliers stay visible at the rim.
 */
static void cloud_fill(struct gsm_symbol_cloud *cloud, const float *x,
                       const float *y, float y_sign,
                       const unsigned char *bits, int n) {
    float magnitude[GSM_SCH_BURST_BITS];
    float reference;
    int i;

    if (n <= 0)
        return;
    for (i = 0; i < n; i++)
        magnitude[i] = sqrtf(x[i] * x[i] + y[i] * y[i]);
    qsort(magnitude, (size_t)n, sizeof(*magnitude), compare_float);
    reference = magnitude[(int)((double)(n - 1) * 0.9)];
    if (reference < 1e-9f)
        reference = 1e-9f;
    for (i = 0; i < n; i++) {
        float scaled;

        cloud->x[i] = x[i] / reference;
        cloud->y[i] = y_sign * y[i] / reference;
        cloud->bit[i] = bits[i];
        scaled = sqrtf(cloud->x[i] * cloud->x[i] +
                       cloud->y[i] * cloud->y[i]);
        if (scaled > 1.4f) {
            cloud->x[i] *= 1.4f / scaled;
            cloud->y[i] *= 1.4f / scaled;
        }
    }
}

/* The strongest broadcast channel, or only the strongest one: a channel with
   no broadcast on it is worth a try and is not an answer. */
static void scan_note(const struct band_scan *scan,
                      struct gsm_view_model *out) {
    const struct gsm_scan_session *walk = &scan->walk;
    int arfcn = scan_select_bcch(walk->power, walk->bcch_conf);
    size_t used;

    if (walk->running || !out->have_scan)
        return;
    if (arfcn > 0) {
        snprintf(out->scan_note, sizeof(out->scan_note),
                 "strongest cell ARFCN %d at %.1f dBFS (tone %.2f); click a "
                 "green channel to inspect it", arfcn,
                 (double)walk->power[arfcn], (double)walk->bcch_conf[arfcn]);
    } else {
        arfcn = scan_select_strongest(walk->power);
        snprintf(out->scan_note, sizeof(out->scan_note),
                 "no cell found; strongest channel ARFCN %d at %.1f dBFS, "
                 "click a channel to try it", arfcn,
                 (double)walk->power[arfcn]);
    }
    if (!walk->refused)
        return;
    used = strlen(out->scan_note);
    snprintf(out->scan_note + used, sizeof(out->scan_note) - used,
             "; %d of %d steps refused", walk->refused,
             walk->plan.step_count);
}

static void say_list(const struct gsm_arfcn_list *list, char *out,
                     size_t cap) {
    size_t used = 0;
    int i;

    if (list->state == GSM_LIST_UNHEARD)
        snprintf(out, cap, "not heard yet");
    else if (list->state == GSM_LIST_UNREADABLE)
        snprintf(out, cap, "sent in a format not read here");
    else if (!list->count)
        snprintf(out, cap, "none");
    for (i = 0; i < list->count && used < cap; i++)
        used += (size_t)snprintf(out + used, cap - used, "%s%d", i ? " " : "",
                                 list->arfcn[i]);
}

void gsm_view_model_build(const struct gsm_view *gsm,
                          const struct band_scan *scan,
                          const struct sdr_signal_stats *stats,
                          int stats_ready, int recording, int receiver_mode,
                          struct gsm_view_model *out) {
    int arfcn;

    memset(out, 0, sizeof(*out));

    out->selected_arfcn = gsm->selected_arfcn;
    out->selected_hz = gsm->selected_hz;
    out->sch = sch_reading(gsm, scan, recording, receiver_mode);
    out->bcch = bcch_reading(gsm);
    out->filter = gsm_session_option(&gsm->session, GSM_OPT_FILTER);
    out->fine_cfo = gsm_session_option(&gsm->session, GSM_OPT_FINECFO);
    out->trellis = gsm_session_option(&gsm->session, GSM_OPT_TRELLIS);

    /*
     * The fields under each line are filled only when that line is the one
     * carrying them, and zeroed otherwise -- not left at whatever the last
     * decode held. A reader that showed the previous minute's cell under this
     * minute's heading would be wrong in the one way nobody would question.
     */
    if (out->sch == GSM_SCH_DECODED) {
        const struct gsm_sch_result *sch = &gsm->session.sch;

        out->bsic = sch->bsic;
        out->ncc = sch->ncc;
        out->bcc = sch->bcc;
        out->frame_number = sch->frame_number;
        out->t1 = sch->t1;
        out->t2 = sch->t2;
        out->t3 = sch->t3;
        out->confidence = sch->confidence;
        out->implausible = gsm->session.continuity.implausible;
    }
    if (out->bcch == GSM_BCCH_READ) {
        const struct gsm_cell *cell = &gsm->session.cell;

        out->blocks = cell->blocks;
        out->have_lai = cell->have_lai;
        out->mcc = cell->mcc;
        out->mnc = cell->mnc;
        out->mnc_digits = cell->mnc_digits;
        out->lac = cell->lac;
        out->have_cell_id = cell->have_cell_id;
        out->cell_id = cell->cell_id;
        snprintf(out->last_message, sizeof(out->last_message), "%s",
                 gsm_si_type_name(cell->last_type));
        say_list(&cell->channels, out->channels, sizeof(out->channels));
        say_list(&cell->neighbours, out->neighbours, sizeof(out->neighbours));
    }

    out->signal_stats_ready = stats_ready;
    if (stats_ready)
        out->signal_stats = *stats;

    out->scanning = scan->walk.running;
    out->step = scan->walk.step;
    out->step_count = scan->walk.plan.step_count;
    out->bcch_min_confidence = SCAN_BCCH_MIN_CONF;
    for (arfcn = 0; arfcn < GSM_VIEW_MODEL_CHANNELS; arfcn++) {
        out->power[arfcn] = scan->walk.power[arfcn];
        out->bcch_confidence[arfcn] = scan->walk.bcch_conf[arfcn];
        if (scan->walk.power[arfcn] > SCAN_SENTINEL_DBFS)
            out->have_scan = 1;
    }
    scan_note(scan, out);
    out->channel_base_hz = GSM900_BASE_HZ;
    out->channel_spacing_hz = GSM900_ARFCN_SPACING_HZ;

    /*
     * The analysis charts: the SCH burst's correlation, soft magnitudes and
     * phase, and its constellation. All from the session's symbols, computed
     * by the decode.
     */
    out->sch_valid = gsm->session.sch_valid;
    if (gsm->session.sch_valid) {
        const struct gsm_sch_symbols *sym = &gsm->session.sch_symbols;
        int n = sym->count;

        if (n > GSM_SCH_BURST_BITS)
            n = GSM_SCH_BURST_BITS;
        if (n < 0)
            n = 0;
        out->sch_count = n;
        memcpy(out->corr, sym->corr, sizeof(out->corr));
        memcpy(out->soft_mag, sym->soft_mag, sizeof(out->soft_mag));
        memcpy(out->phase, sym->phase, sizeof(out->phase));
        out->scatter_count = n;
        cloud_fill(&out->differential, sym->diff_im, sym->diff_re, -1.0f,
                   sym->bit, n);
        cloud_fill(&out->derotated, sym->rot_i, sym->rot_q, 1.0f, sym->chan,
                   n);
    }
}
