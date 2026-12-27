#include "model/scope_charts.h"
#include "model/scope_view_model.h"
#include "core/sdr_dsp.h"

size_t scope_scatter_points(const float *i_samples, const float *q_samples,
                            size_t pair_count, float full_scale,
                            float *i_out, float *q_out, size_t capacity) {
    size_t count = pair_count < capacity ? pair_count : capacity;
    size_t n;

    for (n = 0; n < count; n++) {
        size_t index = count == 1 ? 0 : n * (pair_count - 1) / (count - 1);

        i_out[n] = i_samples[index] / full_scale;
        q_out[n] = q_samples[index] / full_scale;
    }
    return count;
}

void scope_charts_magnitude(const struct scope_view_model *svm,
                            struct scope_charts *out) {
    out->magnitude_points = 0;
    if (!svm->have_samples)
        return;
    out->magnitude_min = svm->magnitude_min;
    out->magnitude_mean = svm->magnitude_mean;
    out->magnitude_max = svm->magnitude_max;
    out->physical_magnitude_max = svm->physical_magnitude_max;
    out->duration_ms = (float)svm->duration_ms;
    out->magnitude_points =
        (int)sdr_dsp_peak_bins(svm->magnitudes, svm->pair_count,
                               out->magnitude, SCOPE_CHART_POINTS);
}
