#include "check.h"

#include "runtime/app.h"
#include "core/device_profile.h"
#include "model/scope_charts.h"
#include "model/scope_view_model.h"

#include <string.h>

/*
 * `struct app` is nearly 9 MB, so it is never a stack local or a by-value
 * return here -- a single `static struct app app;` is zeroed explicitly at
 * the top of each test.
 */
/*
 * The four structs the builder reads, and nothing else. It took a `const
 * struct app *`, so this suite filled nine megabytes to set four fields
 * (`.scratch/layer-boundaries/issues/03-*`).
 *
 * `frame` and `sv` stay `static`: a `struct signal_frame` is one whole sample
 * block of samples.
 */
static struct signal_frame frame;
static struct scope_view sv;
static struct receiver_applied applied;
static struct device_profile device;

static struct scope_view_model_input zero_input(void) {
    struct scope_view_model_input in;

    memset(&frame, 0, sizeof(frame));
    memset(&sv, 0, sizeof(sv));
    memset(&applied, 0, sizeof(applied));
    memset(&device, 0, sizeof(device));
    memset(&in, 0, sizeof(in));
    in.frame = &frame;
    in.sv = &sv;
    in.applied = &applied;
    in.device = &device;
    return in;
}

static void test_measurements_pass_through(void) {
    struct scope_view_model_input in = zero_input();
    in.tab = TAB_SCOPE;
    in.live = 1;
    frame.have_samples = 1;
    frame.pair_count = 131072;
    frame.magnitude_min = 1.0f;
    frame.magnitude_mean = 20.0f;
    frame.magnitude_max = 90.0f;
    frame.magnitudes[0] = 5.5f;
    frame.signal_stats_ready = 1;
    frame.signal_stats.snr_db = 12.5f;
    frame.signal_stats.clipping_percent = 0.25f;
    frame.spectrum_ready = 1;
    frame.spectrum_bins = 2048;
    frame.spectrum_windows = 4;
    frame.spectrum_average[3] = -42.0f;
    frame.spectrum_peak[3] = -20.0f;
    applied.frequency_hz = 948400000;
    applied.sample_rate_hz = 2000000;
    applied.ppm = 7;
    applied.generation = 3;
    device.full_scale = 127.5f;

    struct scope_view_model svm;
    scope_view_model_build(&in, &svm);

    check_int("have_samples passes through", svm.have_samples, 1);
    /* The tuning, the rate, the generation and the screen are the
       receiver's model, embedded -- check-receiver-view-model owns their
       arithmetic; what this asserts is that the Scope's builder delegates
       to it rather than filling them a second way. */
    check_int("and whether there is a receiver at all", svm.receiver.live, 1);
    check_int("the embedded receiver model carries the applied frequency",
              (long)svm.receiver.center_hz, 948400000);
    check_int("the embedded receiver model carries the applied rate",
              (long)svm.receiver.sample_rate_hz, 2000000);
    check_int("the embedded receiver model carries the tuning generation",
              (long)svm.receiver.tuning_generation, 3);
    check_str("the embedded receiver model names the screen",
              svm.receiver.screen, "scope");
    check_close("physical_magnitude_max matches device_magnitude_max()",
                svm.physical_magnitude_max,
                device_magnitude_max(&device), 1e-6);

    check_int("spectrum_ready passes through", svm.spectrum_ready, 1);
    check_int("spectrum_bins passes through", svm.spectrum_bins, 2048);
    check_int("spectrum_windows passes through", svm.spectrum_windows, 4);
    check_true("spectrum_average aliases the frame's array",
              svm.spectrum_average == frame.spectrum_average);
    check_true("spectrum_peak aliases the frame's array",
              svm.spectrum_peak == frame.spectrum_peak);
    check_close("a spectrum_average sample reads through the alias",
                svm.spectrum_average[3], -42.0, 1e-6);
    check_close("a spectrum_peak sample reads through the alias",
                svm.spectrum_peak[3], -20.0, 1e-6);

    check_true("magnitudes aliases the frame's array",
              svm.magnitudes == frame.magnitudes);
    check_close("a magnitudes sample reads through the alias",
                svm.magnitudes[0], 5.5, 1e-6);
    check_size("pair_count passes through", svm.pair_count, 131072);
    check_close("magnitude_min passes through", svm.magnitude_min, 1.0, 1e-6);
    check_close("magnitude_mean passes through", svm.magnitude_mean, 20.0, 1e-6);
    check_close("magnitude_max passes through", svm.magnitude_max, 90.0, 1e-6);
    check_close("duration_ms is pair_count over the applied rate",
                svm.duration_ms, 131072.0 * 1000.0 / 2000000.0, 1e-6);

    check_int("signal_stats_ready passes through", svm.signal_stats_ready, 1);
    check_close("signal_stats is a copy, not a pointer",
                svm.signal_stats.snr_db, 12.5, 1e-6);
    check_str("0.25 percent clipped is a fault", svm.receiver.level_verdict,
              "clipping");
    check_true("and the levels are said", strstr(svm.receiver.levels,
               "SNR 12.5 dB") != NULL);
    check_close("every signal_stats field copies",
                svm.signal_stats.clipping_percent, 0.25, 1e-6);
}

/* What a browser's magnitude and scatter charts are given of a block. */
static void test_the_reduced_charts(void) {
    static struct scope_charts charts;
    struct scope_view_model_input in = zero_input();
    struct scope_view_model svm;
    size_t n;

    frame.pair_count = 131072;
    applied.sample_rate_hz = 2000000;
    scope_view_model_build(&in, &svm);
    scope_charts_magnitude(&svm, &charts);
    check_int("no block, no magnitudes", charts.magnitude_points, 0);

    frame.have_samples = 1;
    frame.magnitude_max = 90.0f;
    frame.magnitudes[131071] = 90.0f;
    frame.magnitudes[200] = 50.0f;
    scope_view_model_build(&in, &svm);
    scope_charts_magnitude(&svm, &charts);
    check_int("a block fills every bin", charts.magnitude_points,
              SCOPE_CHART_POINTS);
    check_close("one sample high in a bin is the bin's peak",
                charts.magnitude[1], 50.0, 1e-6);
    check_close("the last sample is in the last bin",
                charts.magnitude[SCOPE_CHART_POINTS - 1], 90.0, 1e-6);
    check_close("the length goes with it", charts.duration_ms, 65.536, 1e-3);

    for (n = 0; n < 131072; n++)
        frame.i_samples[n] = (float)n;
    charts.scatter_points = (int)scope_scatter_points(
        frame.i_samples, frame.q_samples, 131072, 131071.0f, charts.scatter_i,
        charts.scatter_q, SCOPE_CHART_POINTS);
    check_int("the scatter is thinned to what the chart holds",
              charts.scatter_points, SCOPE_CHART_POINTS);
    check_close("from the first sample", charts.scatter_i[0], 0.0, 1e-9);
    check_close("to the last, in units of full scale",
                charts.scatter_i[SCOPE_CHART_POINTS - 1], 1.0, 1e-6);
    check_size("a short block gives what it has",
               scope_scatter_points(frame.i_samples, frame.q_samples, 1, 1.0f,
                                    charts.scatter_i, charts.scatter_q, 8),
               1);
}

/* A block with nothing measured yet: duration is zero rather than a
   division against a rate nothing was measured at. */
static void test_no_samples_yet(void) {
    struct scope_view_model_input in = zero_input();
    applied.sample_rate_hz = 2000000;
    frame.pair_count = 131072; /* stale from a previous block */

    struct scope_view_model svm;
    scope_view_model_build(&in, &svm);

    check_int("have_samples is false", svm.have_samples, 0);
    check_close("duration_ms is zero with no samples", svm.duration_ms, 0.0,
                1e-9);
}

static void test_the_level_verdict(void) {
    struct sdr_signal_stats st;

    memset(&st, 0, sizeof(st));
    st.headroom_db = 12.0f;
    check_str("room to spare", sdr_dsp_level_verdict(&st), "healthy");
    st.headroom_db = 2.5f;
    check_str("under 3 dB left", sdr_dsp_level_verdict(&st), "low headroom");
    st.headroom_db = 0.5f;
    check_str("under 1 dB left", sdr_dsp_level_verdict(&st), "clipping");
    st.headroom_db = 12.0f;
    st.clipping_percent = 0.01f;
    check_str("any clipping", sdr_dsp_level_verdict(&st), "low headroom");
    st.clipping_percent = 0.1f;
    check_str("a tenth of a percent", sdr_dsp_level_verdict(&st), "clipping");
}

int main(void) {
    test_the_level_verdict();
    test_measurements_pass_through();
    test_the_reduced_charts();
    test_no_samples_yet();
    return check_report("the Scope's view model, built from known inputs");
}
