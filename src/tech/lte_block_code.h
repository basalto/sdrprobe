#ifndef LTE_BLOCK_CODE_H
#define LTE_BLOCK_CODE_H

/*
 * The space-frequency block code (36.211 section 6.3.4.3): two symbols on two
 * neighbouring elements from two antenna ports. The first port sends x0 then
 * x1, the second -conj(x1) then conj(x0). The readers undo it; what is here is
 * the way out, for taking a cell that has been read back out of the samples.
 */

/* The two ports that send a pair. With four, successive pairs take ports 0 and
   2, then 1 and 3. With one, only the first counts. */
static inline void lte_pair_ports(int ports, int pair, int *first,
                                  int *second) {
    *first = ports == 4 ? pair & 1 : 0;
    *second = ports == 4 ? *first + 2 : 1;
}

/* One port's channel over the pair on subcarriers `a` and `b`. */
static inline void lte_pair_channel(const float *re, const float *im, int a,
                                    int b, float h[2]) {
    h[0] = 0.5f * (re[a] + re[b]);
    h[1] = 0.5f * (im[a] + im[b]);
}

/* What a receiver hears of a pair. Every value is real then imaginary, and `x`
   and `out` are two of them. An `h1` of zero is a cell with one port. */
static inline void lte_pair_sent(const float h0[2], const float h1[2],
                                 const float x[4], float out[4]) {
    out[0] = h0[0] * x[0] - h0[1] * x[1] - h1[0] * x[2] - h1[1] * x[3];
    out[1] = h0[0] * x[1] + h0[1] * x[0] - h1[1] * x[2] + h1[0] * x[3];
    out[2] = h0[0] * x[2] - h0[1] * x[3] + h1[0] * x[0] + h1[1] * x[1];
    out[3] = h0[0] * x[3] + h0[1] * x[2] + h1[1] * x[0] - h1[0] * x[1];
}

#endif
