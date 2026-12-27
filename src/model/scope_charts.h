#ifndef SCOPE_CHARTS_H
#define SCOPE_CHARTS_H

#include <stddef.h>

struct scope_view_model;

/*
 * The Scope's magnitude and scatter charts, reduced to what a browser can
 * draw. A block is 131072 pairs and raw I/Q does not cross the link
 * (ADR-0027), so the magnitudes go as the peak of each of a fixed number of
 * bins and the scatter as evenly spaced points.
 */
#define SCOPE_CHART_POINTS 1024

struct scope_charts {
    float magnitude_min;
    float magnitude_mean;
    float magnitude_max;
    float physical_magnitude_max;
    float duration_ms;
    int magnitude_points;
    float magnitude[SCOPE_CHART_POINTS];

    /* In units of full scale, as the window's scatter is. */
    int scatter_points;
    float scatter_i[SCOPE_CHART_POINTS];
    float scatter_q[SCOPE_CHART_POINTS];
};

/* Up to `capacity` points evenly spaced through a block, first and last
   included, in units of full scale. The window's scatter uses it too. */
size_t scope_scatter_points(const float *i_samples, const float *q_samples,
                            size_t pair_count, float full_scale,
                            float *i_out, float *q_out, size_t capacity);

void scope_charts_magnitude(const struct scope_view_model *svm,
                            struct scope_charts *out);

#endif
