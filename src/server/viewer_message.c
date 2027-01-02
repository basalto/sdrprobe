#include "server/viewer_message.h"

#include "core/hertz.h"
#include "server/json_writer.h"
#include "server/wire_bytes.h"

#include <stdio.h>
#include <string.h>

/* What has to be left after a list that ends the message. */
#define ROOM_TO_CLOSE 8

/* -------------------------------------------------------------------- */
/* Binary: one array of floats, or two.                                   */
/* -------------------------------------------------------------------- */

struct chart {
    int count;              /* the length of each array */
    int most;               /* and the longest its model can hold */
    const float *a, *b;     /* b is NULL for one array */
    int ranged;             /* lower_hz and upper_hz are sent */
    double lower_hz, upper_hz;
};

static struct chart two(int count, int most, const float *a, const float *b) {
    struct chart c = { count, most, a, b, 0, 0.0, 0.0 };

    return c;
}

static struct chart one(int count, int most, const float *a) {
    return two(count, most, a, NULL);
}

static struct chart across(int count, int most, const float *a,
                           double lower_hz, double upper_hz) {
    struct chart c = { count, most, a, NULL, 1, lower_hz, upper_hz };

    return c;
}

/* The most any chart's array is put together from several. */
#define MADE_MAX (VIEWER_MAGNITUDE_FIGURES + SCOPE_CHART_POINTS)
_Static_assert(3 * GSM_SCH_BURST_BITS <= MADE_MAX, "GSM's three runs fit");

struct made {
    float a[MADE_MAX], b[MADE_MAX];
};

/* Figures first, then the peaks. */
static struct chart magnitude_chart(const struct scope_charts *charts,
                                    struct made *made) {
    int n = charts->magnitude_points;

    if (n <= 0 || n > SCOPE_CHART_POINTS)
        return one(0, 0, NULL);
    made->a[0] = charts->magnitude_min;
    made->a[1] = charts->magnitude_mean;
    made->a[2] = charts->magnitude_max;
    made->a[3] = charts->physical_magnitude_max;
    made->a[4] = charts->duration_ms;
    memcpy(made->a + VIEWER_MAGNITUDE_FIGURES, charts->magnitude,
           (size_t)n * sizeof(made->a[0]));
    return one(VIEWER_MAGNITUDE_FIGURES + n, MADE_MAX, made->a);
}

/* Three runs in each array: the differential cloud, the derotated one, and
   the bit each colours its points by. */
static struct chart gsm_scatter_chart(const struct gsm_view_model *gsm,
                                      struct made *made) {
    int n = gsm->scatter_count, i;

    if (!gsm->sch_valid || n <= 0 || n > GSM_SCH_BURST_BITS)
        return one(0, 0, NULL);
    for (i = 0; i < n; i++) {
        made->a[i] = gsm->differential.x[i];
        made->b[i] = gsm->differential.y[i];
        made->a[n + i] = gsm->derotated.x[i];
        made->b[n + i] = gsm->derotated.y[i];
        made->a[2 * n + i] = gsm->differential.bit[i];
        made->b[2 * n + i] = gsm->derotated.bit[i];
    }
    return two(3 * n, MADE_MAX, made->a, made->b);
}

/*
 * The arrays behind a binary stream. Its count is 0 when nothing has been
 * measured, and then nothing is sent: a page should not have to tell an empty
 * chart from one of no points.
 */
static struct chart chart_of(enum viewer_stream stream,
                             const struct viewer_models *m,
                             struct made *made) {
    switch (stream) {
    case VIEWER_STREAM_SPECTRUM:
        return two(m->scope->spectrum_ready ? m->scope->spectrum_bins : 0,
                   SDR_DSP_FFT_MAX, m->scope->spectrum_average,
                   m->scope->spectrum_peak);
    case VIEWER_STREAM_WATERFALL:
        return one(m->scope->spectrum_ready ? m->scope->spectrum_bins : 0,
                   SDR_DSP_FFT_MAX, m->scope->spectrum_average);
    case VIEWER_STREAM_MAGNITUDE:
        return magnitude_chart(m->charts, made);
    case VIEWER_STREAM_SCATTER:
        return two(m->charts->scatter_points, SCOPE_CHART_POINTS,
                   m->charts->scatter_i, m->charts->scatter_q);
    case VIEWER_STREAM_SURVEY_SPECTRUM:
        return across(m->survey->bins, SURVEY_VIEW_MODEL_MAX_BINS,
                      m->survey->power, m->survey->lower_hz,
                      m->survey->upper_hz);

    /* The multiplex and the sound's spectrum are both at baseband. */
    case VIEWER_STREAM_FM_SPECTRUM:
        return across(m->fm->spectrum_bins, FM_VIEW_MODEL_MAX_BINS,
                      m->fm->spectrum, 0.0,
                      (double)m->fm->spectrum_bins * m->fm->spectrum_bin_hz);
    case VIEWER_STREAM_FM_AUDIO_SPECTRUM:
        return across(m->fm->audio_spectrum_bins, FM_VIEW_MODEL_MAX_BINS,
                      m->fm->audio_spectrum, 0.0,
                      (double)m->fm->audio_spectrum_bins *
                          m->fm->audio_spectrum_bin_hz);
    case VIEWER_STREAM_FM_AUDIO:
        return one(m->fm->audio_points, FM_VIEW_MODEL_AUDIO_POINTS,
                   m->fm->audio_wave);
    case VIEWER_STREAM_FM_SCATTER:
        return two(m->fm->scatter_points, FM_VIEW_MODEL_SCATTER_POINTS,
                   m->fm->scatter_i, m->fm->scatter_q);

    case VIEWER_STREAM_WIFI_SCATTER:
        return two(m->wifi->points, WIFI_TRACE_POINTS, m->wifi->point_i,
                   m->wifi->point_q);
    case VIEWER_STREAM_WIFI_CHANNEL:
        return one(m->wifi->carriers, WIFI_CARRIERS, m->wifi->channel_db);

    case VIEWER_STREAM_TETRA_SCATTER:
        return two(m->tetra->scatter_count, TETRA_VIEW_MODEL_SCATTER,
                   m->tetra->scatter_x, m->tetra->scatter_y);
    case VIEWER_STREAM_TETRA_PROFILE:
        return one(m->tetra->profile_valid ? TETRA_SLOT_SYMBOLS : 0,
                   TETRA_SLOT_SYMBOLS, m->tetra->profile);

    case VIEWER_STREAM_SRD_ENVELOPE:
        return one(m->srd->envelope_count, SRD_VIEW_MODEL_ENVELOPE,
                   m->srd->envelope);
    case VIEWER_STREAM_SRD_CHIPS:
        return one(m->srd->chips_count, SRD_VIEW_MODEL_CHIPS, m->srd->chips);

    case VIEWER_STREAM_ADSB_LANDSCAPE:
        return one(m->adsb->trace_valid ? m->adsb->landscape_count : 0,
                   ADSB_TRACE_LANDSCAPE, m->adsb->landscape);
    case VIEWER_STREAM_ADSB_CONFIDENCE:
        return one(m->adsb->trace_valid ? m->adsb->trace_bits : 0,
                   ADSB_LONG_BITS, m->adsb->confidence);
    case VIEWER_STREAM_ADSB_ENVELOPE:
        return one(m->adsb->trace_valid ? m->adsb->envelope_count : 0,
                   ADSB_TRACE_SAMPLES, m->adsb->envelope);
    /* Margin, then amplitude. */
    case VIEWER_STREAM_ADSB_SCATTER:
        return two(m->adsb->trace_valid ? m->adsb->trace_bits : 0,
                   ADSB_LONG_BITS, m->adsb->scatter_x, m->adsb->scatter_y);

    case VIEWER_STREAM_GSM_CORR:
        return one(m->gsm->sch_valid ? m->gsm->sch_count : 0,
                   GSM_SCH_BURST_BITS, m->gsm->corr);
    case VIEWER_STREAM_GSM_SOFT:
        return one(m->gsm->sch_valid ? m->gsm->sch_count : 0,
                   GSM_SCH_BURST_BITS, m->gsm->soft_mag);
    case VIEWER_STREAM_GSM_PHASE:
        return one(m->gsm->sch_valid ? m->gsm->sch_count : 0,
                   GSM_SCH_BURST_BITS, m->gsm->phase);
    case VIEWER_STREAM_GSM_SCATTER:
        return gsm_scatter_chart(m->gsm, made);

    case VIEWER_STREAM_LTE_PSS:
        return one(m->lte->trace_valid ? m->lte->profile_count : 0,
                   LTE_TRACE_PROFILE, m->lte->profile);
    case VIEWER_STREAM_LTE_SSS:
        return one(m->lte->trace_valid ? m->lte->candidate_count : 0,
                   LTE_N_ID_1_COUNT, m->lte->candidate);
    case VIEWER_STREAM_LTE_CHANNEL:
        return one(m->lte->trace_valid ? m->lte->channel_count : 0,
                   LTE_PBCH_SUBCARRIERS, m->lte->channel_db);
    case VIEWER_STREAM_LTE_PORTS:
        return one(m->lte->port_coherence_valid ? m->lte->port_count : 0,
                   LTE_PORT_COUNT, m->lte->port_coherence);
    case VIEWER_STREAM_LTE_SCATTER:
        return two(m->lte->trace_valid ? m->lte->element_count : 0,
                   LTE_PBCH_RESOURCE_ELEMENTS, m->lte->element_i,
                   m->lte->element_q);

    case VIEWER_STREAM_NR_PSS:
        return one(m->nr->chart.valid ? NR_PROFILE_COUNT : 0,
                   NR_PROFILE_COUNT, m->nr->chart.profile);
    case VIEWER_STREAM_NR_SSS:
        return one(m->nr->chart.valid ? NR_N_ID_1_COUNT : 0, NR_N_ID_1_COUNT,
                   m->nr->chart.identity);
    case VIEWER_STREAM_NR_CHANNEL:
        return one(m->nr->chart.valid ? NR_SYNC_BLOCK_SUBCARRIERS : 0,
                   NR_SYNC_BLOCK_SUBCARRIERS, m->nr->chart.channel_db);
    case VIEWER_STREAM_NR_INDEX:
        return one(m->nr->chart.valid ? NR_MIB_BLOCKS : 0, NR_MIB_BLOCKS,
                   m->nr->chart.index_fit);
    case VIEWER_STREAM_NR_SCATTER:
        return two(m->nr->chart.valid ? NR_BROADCAST_ELEMENTS : 0,
                   NR_BROADCAST_ELEMENTS, m->nr->chart.element_i,
                   m->nr->chart.element_q);
    default:
        return one(0, 0, NULL);
    }
}

static long binary_message(enum viewer_stream stream,
                           const struct viewer_models *m, uint8_t *out,
                           size_t cap) {
    struct made made;
    struct chart c = chart_of(stream, m, &made);
    uint8_t *p = out;

    /* A count past its array is a fault somewhere else: what follows the
       array is not the chart's. */
    if (c.count <= 0 || c.count > c.most)
        return 0;
    if ((size_t)(c.ranged ? VIEWER_RANGE_HEADER_BYTES
                          : VIEWER_LINK_HEADER_BYTES) +
            (size_t)c.count * (c.b ? 2 : 1) * sizeof(float) > cap)
        return VIEWER_MESSAGE_TOO_LONG;
    *p++ = VIEWER_LINK_PROTOCOL_VERSION;
    *p++ = (uint8_t)viewer_stream_info(stream)->message_type;
    p = put_u16le(p, 0);
    p = put_u32le(p, m->tuning_generation);
    p = put_u64le(p, m->now_ms);
    p = put_u32le(p, (uint32_t)c.count);
    if (c.ranged) {
        p = put_u64le(p, hertz_of(c.lower_hz));
        p = put_u64le(p, hertz_of(c.upper_hz));
    }
    p = put_floats_le(p, c.a, c.count);
    if (c.b)
        p = put_floats_le(p, c.b, c.count);
    return (long)(p - out);
}

/* -------------------------------------------------------------------- */
/* JSON: one object each, its `type` the stream's name.                   */
/* -------------------------------------------------------------------- */

static void timestamp(struct json_writer *w, const struct viewer_models *m) {
    json_value(w, "timestamp_ms", "%llu", (unsigned long long)m->now_ms);
}

static void numbers(struct json_writer *w, const char *key, const int *values,
                    int count) {
    int i;

    json_open(w, key, '[');
    for (i = 0; i < count; i++)
        json_value(w, NULL, "%d", values[i]);
    json_close(w, ']');
}

static void strings(struct json_writer *w, const char *key,
                    const char *const *values, int count) {
    int i;

    json_open(w, key, '[');
    for (i = 0; i < count; i++)
        json_string(w, NULL, values[i]);
    json_close(w, ']');
}

static void receiver_state(struct json_writer *w,
                           const struct viewer_models *m) {
    const struct receiver_view_model *r = m->receiver;
    const struct signal_view_model *s = &r->signal;
    int i;

    json_string(w, "screen", r->screen);
    json_bool(w, "live", r->live);
    json_open(w, "recording", '{');
    json_bool(w, "active", r->recording);
    json_value(w, "seconds", "%.1f", r->recording_seconds);
    json_string(w, "path", r->recording_path);
    json_string(w, "error", r->recording_error);
    json_close(w, '}');

    /* What is picked off a waterfall, and null when nothing is. */
    if (!s->picked) {
        json_value(w, "signal", "null");
    } else {
        json_open(w, "signal", '{');
        json_value(w, "hz", "%.0f", s->hz);
        if (!s->reported) {
            json_value(w, "report", "null");
        } else {
            json_open(w, "report", '[');
            for (i = 0; i < s->line_count; i++) {
                json_open(w, NULL, '{');
                json_string(w, "label", s->lines[i].label);
                json_string(w, "text", s->lines[i].text);
                json_string(w, "tone",
                            signal_report_tone_name(s->lines[i].tone));
                json_close(w, '}');
            }
            json_close(w, ']');
        }
        json_close(w, '}');
    }
    json_string(w, "signal_notice", s->notice);

    json_value(w, "center_hz", "%" PRIhertz, r->center_hz);
    json_value(w, "sample_rate_hz", "%u", r->sample_rate_hz);
    json_value(w, "ppm", "%g", r->ppm);
    json_value(w, "tuning_generation", "%u", r->tuning_generation);
    json_value(w, "fft_size", "%d", r->fft_size);
    json_string(w, "version", r->version);
    json_open(w, "correction", '{');
    json_string(w, "health", r->correction_health);
    json_string(w, "text", r->correction);
    json_close(w, '}');
    json_string(w, "clock", r->clock);
    json_bool(w, "gps", r->gps);
    json_string(w, "source", r->source);
    json_string(w, "failure", r->failure);
    json_open(w, "levels", '{');
    json_string(w, "text", r->levels);
    json_string(w, "verdict", r->level_verdict);
    json_close(w, '}');
    json_value(w, "waterfall_floor_dbfs", "%.1f",
               (double)r->waterfall_floor_dbfs);
    json_value(w, "waterfall_top_dbfs", "%.1f",
               (double)r->waterfall_top_dbfs);
}

/* Room for what follows the candidates: the quiet ones, the bands, the
   allocations, the places and the panel of the one selected. */
#define SURVEY_ROOM_AFTER_CANDIDATES 49152

static void survey_state(struct json_writer *w,
                         const struct viewer_models *m) {
    const struct survey_view_model *s = m->survey;
    const struct survey_detail_view *d = m->survey_detail;
    const char *ppm[SURVEY_VIEW_MODEL_PLACES];
    const char *here[2] = { s->site, s->antenna };
    int n = s->candidate_count, i;

    if (n < 0)
        n = 0;
    if (n > SURVEY_MAX_PEAKS)
        n = SURVEY_MAX_PEAKS;
    json_bool(w, "sweeping", s->sweeping);
    json_bool(w, "watching", s->watching);
    json_bool(w, "can_go_back", s->can_go_back);
    json_value(w, "step", "%d", s->step);
    json_value(w, "step_count", "%d", s->step_count);
    json_value(w, "asking", "%d", s->asking);
    json_value(w, "ask_count", "%d", s->ask_count);
    json_value(w, "changes", "%d", s->change_count);
    json_value(w, "watch_sweeps", "%d", s->watch_sweeps);
    json_string(w, "status", s->status);
    json_value(w, "lower_hz", "%.0f", s->lower_hz);
    json_value(w, "upper_hz", "%.0f", s->upper_hz);
    json_value(w, "candidate_count", "%d", n);

    json_open(w, "candidates", '[');
    for (i = 0; i < n; i++) {
        const struct survey_candidate_view *c = &s->candidates[i];
        struct json_writer before = *w;

        json_open(w, NULL, '{');
        json_value(w, "hz", "%.0f", c->hz);
        json_value(w, "power_dbfs", "%.1f", (double)c->power_dbfs);
        json_bool(w, "has_carrier", c->has_carrier);
        json_value(w, "width_hz", "%.0f", c->has_carrier ? c->width_hz : 0.0);
        json_string(w, "shape",
                    c->has_carrier ? survey_shape_name(c->shape) : "-");
        json_string(w, "seen", site_seen_name(c->seen));
        json_string(w, "mark", survey_mark_name(c->mark));
        json_close(w, '}');
        if (!json_keep(w, &before, SURVEY_ROOM_AFTER_CANDIDATES))
            break;
    }
    json_close(w, ']');

    json_open(w, "missing", '[');
    for (i = 0; i < s->missing_count; i++) {
        json_open(w, NULL, '{');
        json_value(w, "hz", "%.0f", s->missing[i].hz);
        json_string(w, "heard", s->missing[i].heard);
        json_close(w, '}');
    }
    json_close(w, ']');

    json_open(w, "bands", '[');
    for (i = 0; i < s->band_count; i++) {
        json_open(w, NULL, '{');
        json_string(w, "name", s->bands[i].name);
        json_value(w, "from_hz", "%.0f", s->bands[i].from_hz);
        json_value(w, "to_hz", "%.0f", s->bands[i].to_hz);
        json_value(w, "dwell_s", "%.2f", s->bands[i].dwell_s);
        json_close(w, '}');
    }
    json_close(w, ']');

    json_open(w, "allocations", '[');
    for (i = 0; i < s->allocation_count; i++) {
        json_open(w, NULL, '{');
        json_string(w, "name", s->allocations[i].name);
        json_value(w, "lower_hz", "%.0f", s->allocations[i].lower_hz);
        json_value(w, "upper_hz", "%.0f", s->allocations[i].upper_hz);
        json_close(w, '}');
    }
    json_close(w, ']');

    strings(w, "sites", s->sites, s->site_count);
    for (i = 0; i < s->site_count; i++)
        ppm[i] = s->site_ppm[i];
    strings(w, "site_ppm", ppm, s->site_count);
    strings(w, "antennas", s->antennas, s->antenna_count);
    strings(w, "installation", here, s->site ? 2 : 0);

    json_open(w, "detail", '{');
    json_bool(w, "selected", d->selected);
    json_value(w, "index", "%d", d->index);
    json_string(w, "inspect_label", d->inspect_label);
    json_open(w, "lines", '[');
    for (i = 0; i < d->line_count; i++) {
        json_open(w, NULL, '{');
        json_string(w, "text", d->line[i].text);
        json_value(w, "indent", "%d", d->line[i].indent);
        json_string(w, "tone", survey_detail_tone_name(d->line[i].tone));
        json_close(w, '}');
    }
    json_close(w, ']');
    json_close(w, '}');
}

static void fm_state(struct json_writer *w, const struct viewer_models *m) {
    const struct fm_view_model *f = m->fm;
    int i;

    json_bool(w, "pilot_locked", f->pilot_locked);
    json_value(w, "pilot_hz", "%.2f", f->pilot_hz);
    json_value(w, "pilot_ppm", "%.1f", f->pilot_ppm);
    json_value(w, "pilot_coherence", "%.3f", f->pilot_coherence);
    json_bool(w, "broadcast_stereo", f->broadcast_stereo);
    json_value(w, "timing_offset", "%d", f->timing_offset);
    json_value(w, "timing_samples_per_symbol", "%d",
               f->timing_samples_per_symbol);
    json_value(w, "axis_radians", "%.2f", f->axis_radians);
    json_bool(w, "pi_valid", f->pi_valid);
    json_value(w, "pi", "%u", f->pi);
    json_value(w, "pi_repeats", "%d", f->pi_repeats);
    json_bool(w, "ps_valid", f->ps_valid);
    json_string(w, "ps", f->ps);
    json_value(w, "ps_segments", "%d", f->ps_segments);
    json_bool(w, "pty_valid", f->pty_valid);
    json_string(w, "pty_name", f->pty_name);
    json_string(w, "traffic", f->traffic);
    json_bool(w, "rt_valid", f->rt_valid);
    json_string(w, "rt", f->rt);
    json_value(w, "bits", "%ld", f->bits);
    json_value(w, "blocks_matched", "%ld", f->blocks_matched);
    json_value(w, "groups", "%ld", f->groups);
    json_value(w, "identified", "%ld", f->identified);
    json_value(w, "named", "%ld", f->named);
    json_string(w, "reading", f->reading);
    json_string(w, "reading_tone", fm_reading_tone_name(f->reading_tone));
    json_bool(w, "scanning", f->scanning);
    json_string(w, "scan_status", f->scan_status);
    json_value(w, "audio_seconds", "%.4f", f->audio_seconds);

    /* Two small charts, which ride here rather than on streams of their
       own. */
    json_open(w, "timing_energy", '[');
    for (i = 0; i < FM_RDS_SAMPLES_PER_SYMBOL; i++)
        json_value(w, NULL, "%.4f", f->timing_energy[i]);
    json_close(w, ']');
    numbers(w, "groups_by_type", f->groups_by_type,
            (int)(sizeof(f->groups_by_type) / sizeof(f->groups_by_type[0])));

    json_open(w, "stations", '[');
    for (i = 0; i < f->station_count; i++) {
        const struct fm_model_station *st = &f->stations[i];
        struct json_writer before = *w;

        json_open(w, NULL, '{');
        json_value(w, "hz", "%.0f", st->frequency_hz);
        json_value(w, "dbfs", "%.1f", (double)st->power_dbfs);
        json_bool(w, "stereo", st->stereo);
        json_bool(w, "rds", st->rds);
        json_bool(w, "pi_valid", st->pi_valid);
        json_value(w, "pi", "%u", st->pi);
        json_string(w, "name", st->ps);
        json_close(w, '}');
        if (!json_keep(w, &before, ROOM_TO_CLOSE))
            break;
    }
    json_close(w, ']');
}

static void gsm_state(struct json_writer *w, const struct viewer_models *m) {
    const struct gsm_view_model *g = m->gsm;
    int i;

    json_value(w, "arfcn", "%d", g->selected_arfcn);
    json_value(w, "carrier_hz", "%.0f", g->selected_hz);
    json_string(w, "sch", gsm_sch_reading_name(g->sch));
    json_value(w, "bsic", "%d", g->bsic);
    json_value(w, "ncc", "%d", g->ncc);
    json_value(w, "bcc", "%d", g->bcc);
    json_value(w, "frame_number", "%d", g->frame_number);
    json_value(w, "t1", "%d", g->t1);
    json_value(w, "t2", "%d", g->t2);
    json_value(w, "t3", "%d", g->t3);
    json_value(w, "confidence", "%.2f", (double)g->confidence);
    json_bool(w, "implausible", g->implausible);
    json_string(w, "bcch", gsm_bcch_reading_name(g->bcch));
    json_value(w, "blocks", "%d", g->blocks);
    json_bool(w, "have_lai", g->have_lai);
    json_value(w, "mcc", "%d", g->mcc);
    json_value(w, "mnc", "%d", g->mnc);
    json_value(w, "mnc_digits", "%d", g->mnc_digits);
    json_value(w, "lac", "%d", g->lac);
    json_bool(w, "have_cell_id", g->have_cell_id);
    json_value(w, "cell_id", "%d", g->cell_id);
    json_bool(w, "stats_ready", g->signal_stats_ready);
    json_value(w, "noise", "%.2f", (double)g->signal_stats.noise_magnitude);
    json_value(w, "signal", "%.2f", (double)g->signal_stats.signal_magnitude);
    json_value(w, "snr_db", "%.1f", (double)g->signal_stats.snr_db);
    json_value(w, "clipping_percent", "%.4f",
               (double)g->signal_stats.clipping_percent);
    json_value(w, "headroom_db", "%.1f", (double)g->signal_stats.headroom_db);
    json_bool(w, "scanning", g->scanning);
    json_value(w, "step", "%d", g->step);
    json_value(w, "step_count", "%d", g->step_count);
    json_bool(w, "have_scan", g->have_scan);
    json_string(w, "scan_note", g->scan_note);
    json_value(w, "channel_base_hz", "%.0f", g->channel_base_hz);
    json_value(w, "channel_spacing_hz", "%.0f", g->channel_spacing_hz);
    json_bool(w, "filter", g->filter);
    json_bool(w, "fncfo", g->fine_cfo);
    json_bool(w, "trellis", g->trellis);
    json_string(w, "last_message", g->last_message);
    json_string(w, "channels", g->channels);
    json_string(w, "neighbours", g->neighbours);

    /* Whole rather than only the channels visited: which were not looked at
       is what `have_scan` is about. */
    json_open(w, "power", '[');
    for (i = 0; i < GSM_VIEW_MODEL_CHANNELS; i++)
        json_value(w, NULL, "%.1f", (double)g->power[i]);
    json_close(w, ']');
    json_open(w, "bcch_confidence", '[');
    for (i = 0; i < GSM_VIEW_MODEL_CHANNELS; i++)
        json_value(w, NULL, "%.2f", (double)g->bcch_confidence[i]);
    json_close(w, ']');
    json_value(w, "bcch_min_confidence", "%.2f",
               (double)g->bcch_min_confidence);
}

static void count(struct json_writer *w, const char *key, uint64_t value) {
    json_value(w, key, "%llu", (unsigned long long)value);
}

/* The newest of the log is sent whole every time: this link drops messages,
   and an increment lost would be an aircraft lost. */
static void adsb_state(struct json_writer *w, const struct viewer_models *m) {
    const struct adsb_view_model *a = m->adsb;
    int i;

    json_value(w, "now_seconds", "%.3f",
               m->now_seconds - m->began_seconds);
    json_bool(w, "ready", a->ready);
    json_string(w, "readiness", adsb_readiness_name(a->readiness));
    json_bool(w, "funnel_warn", a->funnel_warn);
    json_bool(w, "hold", a->hold);
    json_string(w, "trace", a->trace_text);
    json_bool(w, "trace_ok", a->trace_crc_ok);
    count(w, "frames", a->frames_total);
    count(w, "positions", a->positions_total);
    count(w, "preambles", a->totals.preambles);
    count(w, "shaped", a->totals.attempts);
    count(w, "crc_failed", a->totals.crc_failed);
    count(w, "decoded", a->totals.decoded);
    count(w, "block_preambles", a->block.preambles);
    count(w, "block_shaped", a->block.attempts);
    count(w, "block_crc_failed", a->block.crc_failed);
    count(w, "block_decoded", a->block.decoded);
    json_value(w, "channel_hz", "%" PRIhertz, a->channel_hz);
    json_open(w, "log", '[');
    for (i = 0; i < a->log_count; i++) {
        const struct adsb_log_entry *e = &a->log[i];
        struct json_writer before = *w;

        json_open(w, NULL, '{');
        json_string(w, "stamp", e->stamp);
        json_string(w, "icao", e->icao);
        json_string(w, "label", e->label);
        json_string(w, "detail", e->detail);
        json_string(w, "raw", e->raw);
        json_value(w, "time", "%.3f", e->time - m->began_seconds);
        json_bool(w, "highlight", e->highlight);
        json_close(w, '}');
        if (!json_keep(w, &before, ROOM_TO_CLOSE))
            break;
    }
    json_close(w, ']');
}

static void tetra_state(struct json_writer *w, const struct viewer_models *m) {
    const struct tetra_view_model *t = m->tetra;
    int i;

    json_bool(w, "rate_supported", t->rate_supported);
    json_value(w, "lock", "%.3f", (double)t->lock);
    json_value(w, "offset_hz", "%.1f", t->offset_hz);
    json_bool(w, "have_identity", t->have_identity);
    json_value(w, "mcc", "%d", t->mcc);
    json_value(w, "mnc", "%d", t->mnc);
    json_value(w, "colour", "%d", t->colour);
    json_value(w, "la", "%d", t->la);
    json_bool(w, "la_read", t->la_read);
    json_string(w, "marker", t->marker_label);
    json_value(w, "bursts", "%d", t->bursts);
    json_value(w, "blocks", "%d", t->blocks);
    json_value(w, "broadcast", "%d", t->broadcast);
    count(w, "bursts_total", t->bursts_total);
    count(w, "blocks_total", t->blocks_total);
    count(w, "broadcast_total", t->broadcast_total);
    count(w, "blocks_failed", t->blocks_failed);
    json_bool(w, "profile_valid", t->profile_valid);
    json_value(w, "profile_fixed", "%d", t->profile_fixed);
    json_open(w, "log", '[');
    for (i = 0; i < t->log_count; i++) {
        const struct tetra_log_entry *e = &t->log[i];
        struct json_writer before = *w;

        json_open(w, NULL, '{');
        json_value(w, "at", "%.2f", e->at - m->began_seconds);
        json_value(w, "mcc", "%d", e->mcc);
        json_value(w, "mnc", "%d", e->mnc);
        json_value(w, "colour", "%d", e->colour);
        json_value(w, "la", "%d", e->la);
        json_value(w, "bursts", "%d", e->bursts);
        json_value(w, "blocks", "%d", e->blocks);
        json_value(w, "broadcast", "%d", e->broadcast);
        json_close(w, '}');
        if (!json_keep(w, &before, ROOM_TO_CLOSE))
            break;
    }
    json_close(w, ']');
}

/* The first bytes of a frame, which is what the table shows, as hex. */
#define SRD_BYTES_SHOWN 16

static void srd_state(struct json_writer *w, const struct viewer_models *m) {
    const struct srd_view_model *s = m->srd;
    int i;

    json_value(w, "now_seconds", "%.3f",
               m->now_seconds - m->began_seconds);
    json_bool(w, "ready", s->ready);
    json_string(w, "readiness", srd_readiness_name(s->readiness));
    json_value(w, "centre_hz", "%.0f", s->centre_hz);
    json_value(w, "transmissions", "%d", s->transmissions);
    json_value(w, "frames", "%d", s->frames);
    json_bool(w, "have_carrier", s->have_carrier);
    json_value(w, "carrier_offset_hz", "%.1f", s->last_carrier_offset_hz);
    json_bool(w, "have_parameters", s->have_parameters);
    json_string(w, "line_code", s->line_code);
    json_value(w, "chip_us", "%.2f", s->last_chip_us);
    json_value(w, "chip_rate_hz", "%.0f", s->last_chip_rate_hz);
    json_value(w, "over_floor_db", "%.1f", s->last_over_floor_db);
    json_bool(w, "auto_save", s->auto_save);
    json_open(w, "log", '[');
    for (i = 0; i < s->log_count; i++) {
        const struct srd_log_entry *e = &s->log[i].entry;
        struct json_writer before = *w;
        char hex[SRD_BYTES_SHOWN * 3 + 1] = "";
        size_t b;

        for (b = 0; b < e->byte_count && b < SRD_BYTES_SHOWN; b++)
            snprintf(hex + (b ? b * 3 - 1 : 0), 4, "%s%02X", b ? " " : "",
                     e->bytes[b]);
        json_open(w, NULL, '{');
        json_value(w, "at", "%.2f", e->at - m->began_seconds);
        json_string(w, "kind", srd_frame_kind_name(e->kind));
        json_string(w, "modulation", srd_modulation_name(e->modulation));
        json_value(w, "hz", "%.0f", e->absolute_hz);
        json_value(w, "chip_us", "%.2f", e->chip_us);
        json_string(w, "device", s->log[i].device);
        json_string(w, "detail", s->log[i].detail);
        json_string(w, "marker", s->log[i].marker_label);
        json_string(w, "bytes", hex);
        json_close(w, '}');
        if (!json_keep(w, &before, ROOM_TO_CLOSE))
            break;
    }
    json_close(w, ']');
}

/* What an LTE cell says about 5G. */
static void nr_offer(struct json_writer *w, const struct lte_view_nr *nr) {
    int i;

    json_open(w, "nr", '{');
    json_string(w, "offer", nr->offer);
    json_string(w, "no_list", nr->no_list);
    json_open(w, "frequencies", '[');
    for (i = 0; i < nr->count; i++) {
        json_open(w, NULL, '{');
        json_value(w, "hz", "%.0f", nr->frequency[i].hz);
        json_string(w, "label", nr->frequency[i].label);
        json_string(w, "refused", nr->frequency[i].refused);
        json_close(w, '}');
    }
    json_close(w, ']');
    json_close(w, '}');
}

/* A cell's blocks, each with its text in the order of the columns. */
static void si_blocks(struct json_writer *w, const struct si_list *list) {
    int i;

    json_open(w, "blocks", '{');
    json_string(w, "note", list->note);
    json_open(w, "rows", '[');
    for (i = 0; i < list->count; i++) {
        const struct si_list_row *row = &list->row[i];
        const char *text[] = { row->name, row->message, row->every, row->sent,
                               row->holds };

        json_open(w, NULL, '{');
        json_bool(w, "on_demand", row->on_demand);
        strings(w, "text", text, (int)(sizeof(text) / sizeof(text[0])));
        json_close(w, '}');
    }
    json_close(w, ']');
    json_close(w, '}');
}

/* The count is what tells a steady cell from a run of one block. */
static void lte_statistic(struct json_writer *w, const char *key,
                          const struct lte_stat *s) {
    json_open(w, key, '{');
    json_value(w, "min", "%.2f", (double)s->min);
    json_value(w, "mean", "%.2f", (double)lte_stat_mean(s));
    json_value(w, "max", "%.2f", (double)s->max);
    json_value(w, "count", "%lu", s->count);
    json_close(w, '}');
}

static void lte_state(struct json_writer *w, const struct viewer_models *m) {
    const struct lte_view_model *l = m->lte;
    int i;

    json_value(w, "earfcn", "%d", l->earfcn);
    json_value(w, "centre_hz", "%.0f", l->centre_hz);
    json_value(w, "band", "%d", l->band);
    json_value(w, "tuned_band", "%d", l->tuned_band);
    json_string(w, "tuned_band_name", l->tuned_band_name);
    count(w, "blocks_seen", l->blocks_seen);
    count(w, "cells_found", l->cells_found);
    count(w, "mibs_decoded", l->mibs_decoded);
    count(w, "mibs_confirmed", l->mibs_confirmed);
    json_string(w, "status", l->status);
    json_bool(w, "cell_valid", l->cell_valid);
    json_value(w, "pci", "%d", l->pci);
    json_value(w, "n_id_1", "%d", l->n_id_1);
    json_value(w, "n_id_2", "%d", l->n_id_2);
    json_bool(w, "extended_cp", l->extended_cp);
    json_value(w, "subframe_sample", "%d", l->subframe_sample);
    json_bool(w, "second_half", l->second_half);
    json_value(w, "crystal_ppm", "%.2f", l->crystal_ppm);
    json_value(w, "crystal_subcarriers", "%d", l->crystal_subcarriers);
    json_value(w, "cell_age_seconds", "%.1f", l->cell_age_seconds);
    json_bool(w, "mib_valid", l->mib_valid);
    json_value(w, "bandwidth_rb", "%d", l->bandwidth_rb);
    json_value(w, "bandwidth_mhz", "%.2f", l->bandwidth_mhz);
    json_string(w, "phich", l->phich);
    json_value(w, "frame_number", "%d", l->frame_number);
    json_value(w, "quarter", "%d", l->quarter);
    json_value(w, "antenna_ports", "%d", l->antenna_ports);
    json_value(w, "mib_age_seconds", "%.1f", l->mib_age_seconds);
    json_bool(w, "sib1_valid", l->sib1_valid);
    json_string(w, "operators", l->operators);
    json_value(w, "tracking_area", "%d", l->tracking_area);
    json_value(w, "lte_cell_identity", "%u", l->lte_cell_identity);
    json_bool(w, "barred", l->barred);
    json_value(w, "sib1_band", "%d", l->sib1_band);
    json_string(w, "sib1_note", l->sib1_note);
    json_bool(w, "sib1_reading", l->sib1_reading);
    json_bool(w, "sib1_can_read_again", l->sib1_can_read_again);
    json_bool(w, "on_grid", l->on_grid);
    json_bool(w, "funnel_warn", l->funnel_warn);
    json_string(w, "marker", l->marker_label);
    json_value(w, "marker_hz", "%.0f", l->marker_hz);
    json_bool(w, "scanning", l->scanning);
    json_value(w, "scan_selected", "%d", l->scan_selected);
    json_string(w, "scan_progress", l->scan_progress);
    json_string(w, "scan_note", l->scan_note);
    json_string(w, "scan_cost", l->scan_cost);
    numbers(w, "bands", l->bands, l->band_count);
    json_string(w, "cell_under", l->cell_under);
    nr_offer(w, &l->nr);
    si_blocks(w, &l->blocks);

    json_open(w, "here", '[');
    for (i = 0; i < l->here_count; i++) {
        json_open(w, NULL, '{');
        json_value(w, "pci", "%d", l->here[i].pci);
        json_bool(w, "shown", l->here[i].shown);
        json_bool(w, "picked", l->here[i].picked);
        json_string(w, "operators", l->here[i].operators);
        json_close(w, '}');
    }
    json_close(w, ']');

    json_open(w, "stats", '{');
    lte_statistic(w, "frequency_khz", &l->stats.frequency_khz);
    lte_statistic(w, "pss", &l->stats.pss);
    lte_statistic(w, "sss", &l->stats.sss);
    lte_statistic(w, "rsrp_dbfs", &l->stats.rsrp_dbfs);
    lte_statistic(w, "rsrq_db", &l->stats.rsrq_db);
    lte_statistic(w, "sinr_db", &l->stats.sinr_db);
    lte_statistic(w, "delay_ns", &l->stats.delay_ns);
    lte_statistic(w, "spread_ns", &l->stats.spread_ns);
    lte_statistic(w, "drift_hz", &l->stats.drift_hz);
    lte_statistic(w, "ports", &l->stats.ports);
    json_close(w, '}');

    /* Sentences, and a page that put them in other words would be deciding
       again about the same numbers. */
    json_open(w, "findings", '[');
    for (i = 0; i < l->findings.count; i++)
        json_string(w, NULL, l->findings.line[i]);
    json_close(w, ']');

    json_open(w, "found", '[');
    for (i = 0; i < l->found_count; i++) {
        const struct lte_view_found *f = &l->found[i];
        struct json_writer before = *w;

        json_open(w, NULL, '{');
        json_value(w, "earfcn", "%u", f->earfcn);
        json_value(w, "hz", "%.0f", (double)f->frequency_hz);
        json_value(w, "pci", "%d", f->pci);
        json_value(w, "pss", "%.2f", (double)f->pss);
        json_value(w, "sss_margin", "%.2f", (double)f->sss_margin);
        json_string(w, "operators", f->operators);
        json_bool(w, "operators_read", f->operators_read);
        json_string(w, "tracking_area", f->tracking_area);
        json_string(w, "cell_identity", f->cell_identity);
        nr_offer(w, &f->nr);
        json_close(w, '}');
        if (!json_keep(w, &before, ROOM_TO_CLOSE))
            break;
    }
    json_close(w, ']');
}

static void nr_state(struct json_writer *w, const struct viewer_models *m) {
    const struct nr_view_model *n = m->nr;
    int i, k;

    json_value(w, "band", "%d", n->band);
    json_value(w, "lower_hz", "%.0f", n->lower_hz);
    json_value(w, "upper_hz", "%.0f", n->upper_hz);
    json_bool(w, "can_start", n->can_start);
    json_bool(w, "scanning", n->scanning);
    json_bool(w, "ended_badly", n->ended_badly);
    json_string(w, "note", n->note);
    json_bool(w, "measured", n->chart.valid);
    json_string(w, "watch_note", n->watch_note);
    json_string(w, "other_note", n->other_note);
    numbers(w, "bands", n->bands, n->band_count);

    json_open(w, "measures", '[');
    for (i = 0; i < NR_STAT_COUNT; i++) {
        const struct nr_view_measure *v = &n->measure[i];
        const char *text[] = { v->name, v->now, v->min, v->mean, v->max };

        strings(w, NULL, text, (int)(sizeof(text) / sizeof(text[0])));
    }
    json_close(w, ']');

    json_open(w, "marks", '[');
    for (i = 0; i < n->mark_count; i++) {
        json_open(w, NULL, '{');
        json_value(w, "hz", "%.0f", n->mark[i].hz);
        json_string(w, "label", n->mark[i].label);
        json_close(w, '}');
    }
    json_close(w, ']');

    /* Once, and each cell's values in the same order. */
    json_value(w, "facts_said", "%d", (int)NR_FACTS_SAID);
    json_open(w, "fact_names", '[');
    for (k = 0; k < NR_FACT_COUNT; k++)
        json_string(w, NULL, nr_view_fact_name((enum nr_view_fact)k));
    json_close(w, ']');

    json_open(w, "cells", '[');
    for (i = 0; i < n->cell_count; i++) {
        const struct nr_view_cell *c = &n->cell[i];
        struct json_writer before = *w;

        json_open(w, NULL, '{');
        json_value(w, "entry", "%d", c->entry);
        json_bool(w, "watched", c->watched);
        json_string(w, "sib1_says", c->sib1_says);
        json_value(w, "hz", "%.0f", c->hz);
        json_value(w, "pci", "%d", c->pci);
        json_value(w, "pss", "%.2f", c->pss);
        json_value(w, "sss", "%.2f", c->sss);
        json_string(w, "broadcast", c->broadcast);
        json_bool(w, "operators_read", c->operators_read);
        json_string(w, "operators", c->operators);
        json_string(w, "tracking_areas", c->tracking_areas);
        json_string(w, "cell_identities", c->cell_identities);
        json_open(w, "facts", '[');
        for (k = 0; k < NR_FACT_COUNT; k++)
            json_string(w, NULL, c->fact[k]);
        json_close(w, ']');
        si_blocks(w, &c->blocks);
        json_close(w, '}');
        if (!json_keep(w, &before, ROOM_TO_CLOSE))
            break;
    }
    json_close(w, ']');
}

/* Room for what follows the networks, and for what follows the devices. Names
   can be four times their length and there are four to a device, so a full
   table need not fit; each list ends at the last row that does. */
#define WIFI_ROOM_AFTER_NETWORKS 49152
#define WIFI_ROOM_AFTER_DEVICES 2048

static void wifi_networks(struct json_writer *w,
                          const struct wifi_view_model *s) {
    int i, k;

    json_open(w, "networks", '[');
    for (i = 0; i < s->network_count; i++) {
        const struct wifi_view_network *n = &s->network[i];
        struct json_writer before = *w;

        json_open(w, NULL, '{');
        json_string(w, "address", n->address);
        json_string(w, "name", n->name);
        json_bool(w, "named", n->named);
        json_value(w, "channel", "%d", n->channel);
        json_string(w, "security", n->security);
        if (n->has_level)
            json_value(w, "level_dbfs", "%.0f", (double)n->level_dbfs);
        else
            json_value(w, "level_dbfs", "null");
        json_value(w, "seconds_ago", "%d", n->seconds_ago);
        json_open(w, "facts", '[');
        for (k = 0; k < WIFI_FACT_COUNT; k++)
            json_string(w, NULL, n->fact[k]);
        json_close(w, ']');
        json_close(w, '}');
        if (!json_keep(w, &before, WIFI_ROOM_AFTER_NETWORKS))
            break;
    }
    json_close(w, ']');
}

static void wifi_devices(struct json_writer *w,
                         const struct wifi_view_model *s) {
    int i, k;

    json_open(w, "devices", '[');
    for (i = 0; i < s->device_count; i++) {
        const struct wifi_view_device *d = &s->device[i];
        struct json_writer before = *w;

        json_open(w, NULL, '{');
        json_string(w, "address", d->address);
        json_bool(w, "random", d->random);
        json_string(w, "network",
                    d->network >= 0 ? s->network[d->network].address : "");
        json_value(w, "sent", "%u", d->frames);
        json_value(w, "received", "%u", d->sent_to);
        if (d->has_level)
            json_value(w, "level_dbfs", "%.0f", (double)d->level_dbfs);
        else
            json_value(w, "level_dbfs", "null");
        json_value(w, "seconds_ago", "%d", d->seconds_ago);
        json_open(w, "asked", '[');
        for (k = 0; k < d->asked_count; k++)
            json_string(w, NULL, d->asked[k]);
        json_close(w, ']');
        json_close(w, '}');
        if (!json_keep(w, &before, WIFI_ROOM_AFTER_DEVICES))
            break;
    }
    json_close(w, ']');
}

static void wifi_state(struct json_writer *w, const struct viewer_models *m) {
    const struct wifi_view_model *s = m->wifi;
    const struct wifi_funnel *f = &s->funnel;
    const struct {
        const char *name;
        uint64_t count;
    } funnel[] = {
        { "Looked at", f->opened },
        { "Began as a frame does", f->preambles },
        { "Said its rate and length", f->signals },
        { "Of a newer format, not read", f->unread },
        { "Check failed", f->failed },
        { "Read", f->read }
    };
    size_t k;
    int i;

    json_bool(w, "scanning", s->scanning);
    json_bool(w, "can_move", s->can_move);
    json_bool(w, "can_save", s->can_save);
    json_value(w, "channel", "%d", s->channel);
    numbers(w, "channels", s->channels, s->channel_count);
    json_value(w, "band", "%d", (int)s->band);
    json_open(w, "bands", '[');
    for (i = 0; i < s->band_count; i++) {
        json_open(w, NULL, '{');
        json_value(w, "band", "%d", (int)s->bands[i]);
        json_string(w, "name", wifi_band_name(s->bands[i]));
        json_close(w, '}');
    }
    json_close(w, ']');
    json_string(w, "note", s->note);
    json_bool(w, "warning", s->warning);
    json_string(w, "notice", s->notice);
    json_string(w, "full", s->full);
    json_string(w, "use", s->use);
    json_open(w, "shares", '[');
    for (i = 0; s->have_use && i < WIFI_SHARE_COUNT; i++) {
        json_open(w, NULL, '{');
        json_string(w, "name", wifi_share_name((enum wifi_share)i));
        json_value(w, "percent", "%.1f", (double)s->percent[i]);
        json_close(w, '}');
    }
    json_close(w, ']');
    json_string(w, "look", s->look);
    json_open(w, "funnel", '[');
    for (k = 0; k < sizeof(funnel) / sizeof(funnel[0]); k++) {
        json_open(w, NULL, '{');
        json_string(w, "name", funnel[k].name);
        json_value(w, "count", "%llu", (unsigned long long)funnel[k].count);
        json_close(w, '}');
    }
    json_close(w, ']');
    json_open(w, "fact_names", '[');
    for (i = 0; i < WIFI_FACT_COUNT; i++)
        json_string(w, NULL, wifi_view_fact_name((enum wifi_view_fact)i));
    json_close(w, ']');
    json_value(w, "network_count", "%d", s->network_count);
    json_value(w, "device_count", "%d", s->device_count);
    wifi_networks(w, s);
    wifi_devices(w, s);
}

static void wifi_log(struct json_writer *w, const struct viewer_models *m) {
    const struct wifi_log_view *v = m->wifi_log;
    int i;

    json_string(w, "log_note", v->note);
    json_open(w, "frames", '[');
    for (i = 0; i < v->count; i++) {
        const struct wifi_view_row *e = &v->row[i];
        struct json_writer before = *w;

        json_open(w, NULL, '{');
        json_value(w, "number", "%llu", (unsigned long long)e->number);
        json_value(w, "time", "%.3f", e->at - m->began_seconds);
        json_string(w, "kind", e->kind);
        json_string(w, "from", e->from);
        json_string(w, "to", e->to);
        json_string(w, "name", e->name);
        json_string(w, "rate", e->rate);
        json_value(w, "length", "%d", e->length);
        json_value(w, "level_dbfs", "%.0f", (double)e->level_dbfs);
        json_value(w, "channel", "%d", e->channel);
        json_close(w, '}');
        if (!json_keep(w, &before, ROOM_TO_CLOSE))
            break;
    }
    json_close(w, ']');
}

static void settings_state(struct json_writer *w,
                           const struct viewer_models *m) {
    const struct settings_view_model *s = m->settings;

    json_bool(w, "open", s->open);
    json_bool(w, "dirty", s->dirty);
    json_bool(w, "gain_adjustable", s->gain_adjustable);
    json_value(w, "gain_options", "%d", s->gain_option_count);
    json_value(w, "ppm_min", "%d", s->ppm_min);
    json_value(w, "ppm_max", "%d", s->ppm_max);
    json_string(w, "gain_range", s->gain_range);
    json_value(w, "fft_min", "%d", s->fft_min);
    json_value(w, "fft_max", "%d", s->fft_max);
    json_open(w, "staged", '{');
    json_string(w, "ppm", s->staged_ppm);
    json_string(w, "ppm_note", s->staged_ppm_note);
    json_value(w, "gain_choice", "%d", s->staged_gain_choice);
    json_string(w, "gain", s->staged_gain);
    json_value(w, "fft_size", "%d", s->staged_fft_size);
    json_string(w, "fft", s->staged_fft);
    json_bool(w, "remove_dc", s->staged_remove_dc);
    json_bool(w, "auto_drift", s->staged_auto_drift);
    json_close(w, '}');
    json_open(w, "applied", '{');
    json_value(w, "ppm", "%g", s->applied_ppm);
    json_string(w, "gain", s->applied_gain);
    json_value(w, "fft_size", "%d", s->applied_fft_size);
    json_bool(w, "remove_dc", s->applied_remove_dc);
    json_bool(w, "auto_drift", s->applied_auto_drift);
    json_close(w, '}');
    json_string(w, "error", s->error);
    json_string(w, "notice", s->notice);
}

static void cal_state(struct json_writer *w, const struct viewer_models *m) {
    const struct calibration_view_model *c = m->calibration;
    int i;

    json_bool(w, "open", c->open);
    json_bool(w, "running", c->running);
    json_bool(w, "scanning", c->scanning);
    json_value(w, "technology", "%d", c->technology);
    json_string(w, "channel", c->channel);
    json_value(w, "band", "%d", c->band);
    json_value(w, "expected_hz", "%" PRIhertz, c->expected_hz);
    json_bool(w, "searching", c->searching);
    json_value(w, "measured_hz", "%.1f", c->measured_hz);
    json_value(w, "offset_hz", "%.1f", c->offset_hz);
    json_bool(w, "have_level", c->have_level);
    json_value(w, "peak_dbfs", "%.1f", (double)c->peak_dbfs);
    json_value(w, "prominence_db", "%.1f", (double)c->prominence_db);
    json_string(w, "status", c->status);
    json_string(w, "source", c->source);
    json_value(w, "observed_ppm", "%.2f", c->observed_ppm);
    json_value(w, "centre_ppm", "%.2f", c->centre_ppm);
    json_value(w, "sem_ppm", "%.2f", c->sem_ppm);
    json_value(w, "spread_ppm", "%.2f", c->spread_ppm);
    json_value(w, "measurements", "%d", c->measurements);
    json_value(w, "residuals", "%d", c->residuals);
    json_bool(w, "locked", c->locked);
    json_string(w, "unmet", c->unmet);
    json_value(w, "suggested_ppm", "%g", c->suggested_ppm);
    json_value(w, "applied_ppm", "%g", c->applied_ppm);
    json_string(w, "staged_note", c->staged_note);
    json_string(w, "claim_label", c->claim_label);
    json_open(w, "gsm", '{');
    json_bool(w, "valid", c->gsm_valid);
    json_value(w, "ppm", "%g", c->gsm_ppm);
    json_value(w, "arfcn", "%d", c->gsm_arfcn);
    json_close(w, '}');
    json_open(w, "lte", '{');
    json_bool(w, "valid", c->lte_valid);
    json_value(w, "ppm", "%g", c->lte_ppm);
    json_value(w, "earfcn", "%d", c->lte_earfcn);
    json_close(w, '}');
    json_open(w, "gps", '{');
    json_bool(w, "offered", c->gps_offered);
    json_bool(w, "valid", c->gps_valid);
    json_value(w, "ppm", "%g", c->gps_ppm);
    json_close(w, '}');
    json_string(w, "references_note", c->references_note);
    json_string(w, "passed_note", c->passed_note);
    json_open(w, "passed", '[');
    for (i = 0; i < c->passed_count && i < CALIBRATION_VIEW_PASSED_MAX; i++)
        json_string(w, NULL, c->passed[i]);
    json_close(w, ']');
    json_string(w, "health", c->health);
    json_string(w, "notice", c->drift_notice);
}

/* One column of the charts' points, null where there is nothing. */
#define GPS_COLUMN(w, key, fmt, have, value)                                   \
    do {                                                                       \
        json_open(w, key, '[');                                                \
        for (i = 0; i < g->point_count; i++) {                                 \
            const struct gps_view_point *p = &g->points[i];                    \
                                                                               \
            if (have)                                                          \
                json_value(w, NULL, fmt, value);                               \
            else                                                               \
                json_value(w, NULL, "null");                                   \
        }                                                                      \
        json_close(w, ']');                                                    \
    } while (0)

static void gps_state(struct json_writer *w, const struct viewer_models *m) {
    const struct gps_view_model *g = m->gps;
    int i;

    json_open(w, "rows", '[');
    for (i = 0; i < g->row_count; i++) {
        json_open(w, NULL, '{');
        json_string(w, "label", g->rows[i].label);
        json_string(w, "text", g->rows[i].text);
        json_string(w, "tone", gps_tone_name(g->rows[i].tone));
        json_close(w, '}');
    }
    json_close(w, ']');
    json_string(w, "advice", g->advice);
    GPS_COLUMN(w, "age", "%.0f", 1, p->age);
    GPS_COLUMN(w, "fix", "%d", 1, p->fix);
    GPS_COLUMN(w, "satellites", "%d", 1, p->satellites);
    GPS_COLUMN(w, "hdop", "%.1f", p->have_hdop, p->hdop);
    GPS_COLUMN(w, "crystal_low", "%.3f", p->have_crystal, p->crystal_low);
    GPS_COLUMN(w, "crystal_high", "%.3f", p->have_crystal, p->crystal_high);
    GPS_COLUMN(w, "correction", "%g", 1, p->correction);
    GPS_COLUMN(w, "clock_low", "%.2f", p->have_clock, p->clock_low);
    GPS_COLUMN(w, "clock_high", "%.2f", p->have_clock, p->clock_high);
}

static void gps_position(struct json_writer *w, const struct viewer_models *m) {
    const struct gps_position_view *p = m->gps_position;

    json_bool(w, "known", p->known);
    json_value(w, "latitude", "%.6f", p->latitude);
    json_value(w, "longitude", "%.6f", p->longitude);
    if (p->has_altitude)
        json_value(w, "altitude_m", "%.0f", p->altitude_m);
    else
        json_value(w, "altitude_m", "null");
    json_string(w, "note", p->note);
}

long viewer_message_build(enum viewer_stream stream,
                          const struct viewer_models *models, uint8_t *out,
                          size_t cap) {
    const struct viewer_stream_info *info = viewer_stream_info(stream);
    void (*say)(struct json_writer *, const struct viewer_models *) = NULL;
    struct json_writer w;
    size_t length;

    if (!info || stream == VIEWER_STREAM_FM_SOUND)
        return 0;
    if (info->message_type)
        return binary_message(stream, models, out, cap);
    switch (stream) {
    case VIEWER_STREAM_RECEIVER_STATE: say = receiver_state; break;
    case VIEWER_STREAM_SURVEY_STATE:   say = survey_state; break;
    case VIEWER_STREAM_FM_STATE:       say = fm_state; break;
    case VIEWER_STREAM_GSM_STATE:      say = gsm_state; break;
    case VIEWER_STREAM_ADSB_STATE:     say = adsb_state; break;
    case VIEWER_STREAM_TETRA_STATE:    say = tetra_state; break;
    case VIEWER_STREAM_SRD_STATE:      say = srd_state; break;
    case VIEWER_STREAM_LTE_STATE:      say = lte_state; break;
    case VIEWER_STREAM_NR_STATE:       say = nr_state; break;
    case VIEWER_STREAM_WIFI_STATE:     say = wifi_state; break;
    case VIEWER_STREAM_WIFI_LOG:       say = wifi_log; break;
    case VIEWER_STREAM_SETTINGS_STATE: say = settings_state; break;
    case VIEWER_STREAM_CAL_STATE:      say = cal_state; break;
    case VIEWER_STREAM_GPS_STATE:      say = gps_state; break;
    case VIEWER_STREAM_GPS_POSITION:   say = gps_position; break;
    default:
        return 0;
    }
    json_begin(&w, (char *)out, cap);
    json_open(&w, NULL, '{');
    json_string(&w, "type", info->name);
    /* The one that ends with it, as it always has. */
    if (stream != VIEWER_STREAM_RECEIVER_STATE)
        timestamp(&w, models);
    say(&w, models);
    if (stream == VIEWER_STREAM_RECEIVER_STATE)
        timestamp(&w, models);
    json_close(&w, '}');
    length = json_length(&w);
    return length ? (long)length : VIEWER_MESSAGE_TOO_LONG;
}
