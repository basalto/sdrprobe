#ifndef LTE_DIVERSITY_H
#define LTE_DIVERSITY_H

/*
 * What a receiver hears of two symbols sent on two elements from two antenna
 * ports (36.211 section 6.3.4.3): the first port sends x0 then x1, the second
 * -conj(x1) then conj(x0). It is the way out of what the readers undo, for
 * taking a cell that has been read back out of the samples.
 *
 * Every pair is real then imaginary, and `x` and `out` are two of them. One
 * channel a port for both elements, as the readers have it.
 */
static inline void lte_pair_sent(const float h0[2], const float h1[2],
                                 const float x[4], float out[4]) {
    out[0] = h0[0] * x[0] - h0[1] * x[1] - h1[0] * x[2] - h1[1] * x[3];
    out[1] = h0[0] * x[1] + h0[1] * x[0] - h1[1] * x[2] + h1[0] * x[3];
    out[2] = h0[0] * x[2] - h0[1] * x[3] + h1[0] * x[0] + h1[1] * x[1];
    out[3] = h0[0] * x[3] + h0[1] * x[2] + h1[1] * x[0] - h1[0] * x[1];
}

#endif
