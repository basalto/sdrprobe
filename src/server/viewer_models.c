#define _POSIX_C_SOURCE 200809L

#include "server/viewer_models.h"

#include <stdio.h>

#include "model/adsb_view_model.h"
#include "model/calibration_view_model.h"
#include "model/fm_view_model.h"
#include "model/gps_view_model.h"
#include "model/gsm_view_model.h"
#include "model/lte_view_model.h"
#include "model/nr_view_model.h"
#include "model/receiver_view_model.h"
#include "model/scope_view_model.h"
#include "model/settings_view_model.h"
#include "model/srd_view_model.h"
#include "model/survey_view_model.h"
#include "model/tetra_view_model.h"
#include "model/wifi_view_model.h"
#include "runtime/app.h"
#include "runtime/runtime.h"
#include "server/process_cpu.h"
#include "server/viewer_link.h"
#include "server/viewer_session.h"

static struct scope_view_model scope;
static struct scope_charts charts;
static struct survey_view_model survey;
static struct survey_detail_view survey_detail;
static struct fm_view_model fm;
static struct gsm_view_model gsm;
static struct adsb_view_model adsb;
static struct tetra_view_model tetra;
static struct srd_view_model srd;
static struct lte_view_model lte;
static struct nr_view_model nr;
static struct wifi_view_model wifi;
static struct wifi_log_view wifi_log;
static struct settings_view_model settings;
static struct calibration_view_model calibration;
static struct gps_view_model gps;
static struct gps_position_view gps_position;
static struct process_cpu_sample cpu_before;

struct viewer_models *viewer_models_begin(double began_seconds) {
    static struct viewer_models models = {
        .receiver = &scope.receiver, .scope = &scope, .charts = &charts,
        .survey = &survey, .survey_detail = &survey_detail, .fm = &fm,
        .gsm = &gsm, .adsb = &adsb, .tetra = &tetra, .srd = &srd, .lte = &lte,
        .nr = &nr, .wifi = &wifi, .wifi_log = &wifi_log,
        .settings = &settings, .calibration = &calibration, .gps = &gps,
        .gps_position = &gps_position
    };

    models.began_seconds = began_seconds;
    process_cpu_sample_now(&cpu_before);
    return &models;
}

static void build_scope(struct app *app) {
    struct scope_view_model_input in;
    struct acquisition_recording recording;
    struct signal_view_model signal;

    in.frame = &app->frame;
    in.sv = &app->sv;
    in.applied = &app->applied;
    in.device = &app->device;
    in.tab = (int)app->tab;
    in.decode = (int)app->decode;
    in.settings_open = app->set.open;
    in.calibration_open = app->cal.open;
    in.gps_open = app->gps.open;
    in.live = app->receiver_mode;
    in.waterfall_floor_dbfs = app->waterfall_lower_dbfs;
    acquisition_recording_report(&app->acq, &recording);
    in.recording = &recording;
    signal_view_model_build(&app->signal, monotonic_seconds(), &signal);
    in.signal = &signal;
    scope_view_model_build(&in, &scope);
    receiver_correction_build(&app->cal, monotonic_seconds(), &scope.receiver);
    receiver_clock_build(&app->clock, &scope.receiver);
    snprintf(scope.receiver.source, sizeof(scope.receiver.source), "%s",
             app->source_label);
}

static void build_survey(const struct app *app) {
    struct survey_record_tuning tuning;
    int selected = app->survey.selected;
    double selected_hz = 0.0;

    survey_tuning_from(&tuning, app);
    survey_view_model_build(&app->survey.session, &tuning, &survey);
    survey_places_build(&app->config, &app->installation, &survey);
    /* Which candidate is selected is the survey view's to say; the session has
       what was measured of it. */
    if (selected >= 0 && selected < app->survey.session.peak_count)
        selected_hz = survey_session_bin_hz(
            &app->survey.session, app->survey.session.peaks[selected].index);
    survey_detail_view_build(&app->survey.session, &tuning, selected,
                             selected_hz, &survey_detail);
}

static void build_from_block(struct app *app, const struct viewer_link *link,
                             double now) {
    struct lte_view_context lte_ctx;

    if (viewer_link_wanted(link, VIEWER_STREAM_MAGNITUDE))
        scope_charts_magnitude(&scope, &charts);
    if (viewer_link_wanted(link, VIEWER_STREAM_SCATTER))
        charts.scatter_points = (int)scope_scatter_points(
            app->frame.i_samples, app->frame.q_samples, app->frame.pair_count,
            app->device.full_scale, charts.scatter_i, charts.scatter_q,
            SCOPE_CHART_POINTS);
    build_survey(app);
    fm_view_model_build(&app->fm, &fm);
    gsm_view_model_build(&app->gsm, &app->bandscan, &app->frame.signal_stats,
                         app->frame.signal_stats_ready,
                         acquisition_recording_status(&app->acq, NULL, NULL, 0),
                         app->receiver_mode, &gsm);
    adsb_view_model_build(&app->adsb, app->applied.frequency_hz,
                          app->applied.sample_rate_hz, app->receiver_mode,
                          app->frame.have_samples, &adsb);
    tetra_view_model_build(&app->tetra, &tetra);
    srd_view_model_build(&app->srd, app->applied.frequency_hz,
                         app->applied.sample_rate_hz, app->receiver_mode, &srd);
    lte_view_context_from(app, now, &lte_ctx);
    lte_view_model_build(&app->lte, &lte_ctx, &lte);
    if (viewer_link_wanted(link, VIEWER_STREAM_NR_STATE)) {
        struct nr_view_context nr_ctx;

        nr_view_context_from(app, &nr_ctx);
        nr_view_model_build(&app->nr.scan, &app->nr.watch, &nr_ctx, &nr);
    }
}

static void build_calibration(const struct app *app, double now) {
    calibration_view_model_build(&app->cal, now, app->applied.ppm,
                                 app->bandscan.walk.running,
                                 &app->set.staged_lock, &calibration);
    calibration_claim_build(&app->installation, &calibration);
    calibration_gps_build(&app->clock, &calibration);
    calibration_passed_build(&app->startup.session, &calibration);
}

void viewer_models_build(struct viewer_models *models, struct app *app,
                         const struct viewer_link *link,
                         const struct viewer_schedule *schedule,
                         int spectrum_updated, double now) {
    uint32_t tuning;

    build_scope(app);
    tuning = scope.receiver.tuning_generation;
    models->tuning_generation = tuning;
    models->now_ms = (uint64_t)(monotonic_seconds() * 1000.0);
    models->now_seconds = now;
    if (spectrum_updated)
        build_from_block(app, link, now);

#define ASKED_FOR(stream)                                                      \
    (viewer_link_wanted(link, stream) &&                                       \
     viewer_schedule_due(schedule, stream, spectrum_updated, now, tuning))
    if (ASKED_FOR(VIEWER_STREAM_SETTINGS_STATE))
        settings_view_model_build(&app->set, &app->device, app->receiver_mode,
                                  app->applied_manual_gain,
                                  app->applied_gain_tenths, app->applied.ppm,
                                  app->sv.fft_size, app->remove_dc,
                                  app->cal.auto_drift,
                                  app->applied.sample_rate_hz, &settings);
    if (ASKED_FOR(VIEWER_STREAM_CAL_STATE))
        build_calibration(app, now);
    if (ASKED_FOR(VIEWER_STREAM_GPS_STATE))
        gps_view_model_build(&app->clock, &app->gps.history, app->applied.ppm,
                             now, &gps);
    if (ASKED_FOR(VIEWER_STREAM_GPS_POSITION))
        gps_position_view_build(&app->clock, &gps_position);
    /* The charts are of the same moment, and as often. */
    if (ASKED_FOR(VIEWER_STREAM_WIFI_STATE)) {
        struct wifi_view_context wifi_ctx;

        wifi_view_context_from(app, now, &wifi_ctx);
        wifi_view_model_build(app->wifi.session, &wifi_ctx, &wifi);
    }
    if (ASKED_FOR(VIEWER_STREAM_WIFI_LOG))
        wifi_log_view_build(app->wifi.session, now, &wifi_log);
    /* Whoever asks, so that it is always of the last second. */
    if (viewer_schedule_due(schedule, VIEWER_STREAM_LINK_HEALTH,
                            spectrum_updated, now, tuning)) {
        struct process_cpu_sample cpu_now;

        if (process_cpu_sample_now(&cpu_now) == 0) {
            models->server_cpu_percent = process_cpu_percent(&cpu_before,
                                                             &cpu_now);
            cpu_before = cpu_now;
        }
    }
#undef ASKED_FOR
}
