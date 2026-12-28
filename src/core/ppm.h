#ifndef PPM_H
#define PPM_H

#include <math.h>
#include <stdlib.h>
#include <string.h>

/*
 * A frequency correction, in parts per million.
 *
 * Held to a hundredth, 9.5 Hz at 950 MHz. Finer than any reference here is
 * known to, and coarse enough that two corrections which print the same are
 * equal: "did it change" is asked with `==` all over the program, so every
 * correction measured, typed or read from a file comes through here.
 *
 * Printed with `%g` or `%+g`, which writes a whole one as it always was.
 */
#define PPM_STEPS_PER_PPM 100.0
#define PPM_LIMIT 1000.0

static inline double ppm_step(double ppm) {
    double steps = round(ppm * PPM_STEPS_PER_PPM);

    return steps == 0.0 ? 0.0 : steps / PPM_STEPS_PER_PPM;   /* no -0 */
}

/* A plain decimal and nothing after it, no further out than the limit.
   Returns 0, or -1 leaving `out` alone. */
static inline int ppm_parse(const char *text, double *out) {
    char *end = NULL;
    double value;

    if (!text || !text[0] ||
        text[strspn(text, "+-.0123456789")] != '\0')
        return -1;
    value = strtod(text, &end);
    if (end == text || *end != '\0' || !(fabs(value) <= PPM_LIMIT))
        return -1;
    *out = ppm_step(value);
    return 0;
}

#endif /* PPM_H */
