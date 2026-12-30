#ifndef LTE_SIB1_H
#define LTE_SIB1_H

#include <stddef.h>
#include <stdint.h>

#include "tech/lte_control.h"
#include "tech/lte_dsp.h"

/*
 * Finding System Information Block 1 in one sample block: samples in, the
 * bits of a transport block that passed its parity out (ADR-0030). What the
 * bits say is another file's business.
 *
 * It runs at the whole-cell rate, 1.92 x 2^n MS/s, and it is told whose cell
 * it is reading. That comes from the narrow phase, which has already found the
 * cell and read its Master Information Block, and lte_cell_search() cannot
 * stand in for it: it reports a cell only when a whole subframe 0 is present,
 * and a block a few milliseconds long that holds subframe 5 often has none.
 *
 * SIB1 is in subframe 5 of even frames, so half of the subframe 5s that
 * arrive hold no such message. "Nothing here" is the ordinary answer and not
 * a fault, and the status says which kind of nothing it was.
 */

#define LTE_MAX_RATE_FACTOR LTE_DECIMATE_MAX
#define LTE_SIB1_MAX_BITS 2216

/* 1, 2, 4, 8 or 16 times 1.92 MS/s: the smallest that covers `prb` blocks.
   0 for a width LTE does not have. */
int lte_rate_factor(int prb);

/* Which of those multiples a sample rate is; 0 for any other rate. */
int lte_rate_multiple(double sample_rate);

enum lte_sib1_status {
    LTE_SIB1_NO_SUBFRAME,    /* no whole subframe 5 in these samples */
    LTE_SIB1_NO_MESSAGE,     /* one, and nothing addressed to everybody */
    LTE_SIB1_BAD_PARITY,     /* an assignment whose block did not pass */
    LTE_SIB1_READ
};

struct lte_sib1_block {
    enum lte_sib1_status status;
    size_t subframe_start;       /* in the samples given */
    double frequency_offset_hz;
    int subframes;               /* how many subframe 5s were tried */

    int cfi;
    float cfi_score;             /* agreement with the codeword, to 1 */
    int level;                   /* control channel elements it was read from;
                                    one sent on eight can read from four */
    enum lte_dci_format format;
    int distributed;
    int blocks;
    int redundancy;
    int copies;                  /* how many it took: 1 when read alone */
    int bit_count;
    uint8_t bits[LTE_SIB1_MAX_BITS];
};

/*
 * Scratch space, too large for a stack: the caller keeps one and passes it in.
 * Nothing in it survives a call.
 */
#define LTE_SIB1_NARROW_MAX 65536
struct lte_sib1_work {
    float narrow_i[LTE_SIB1_NARROW_MAX], narrow_q[LTE_SIB1_NARROW_MAX];
    float grid_re[LTE_SUBFRAME_SYMBOLS][LTE_MAX_SUBCARRIERS];
    float grid_im[LTE_SUBFRAME_SYMBOLS][LTE_MAX_SUBCARRIERS];
    float channel_re[4][LTE_MAX_SUBCARRIERS];
    float channel_im[4][LTE_MAX_SUBCARRIERS];
    struct lte_reg regs[LTE_MAX_REGS];
    float soft[2 * LTE_SUBFRAME_SYMBOLS * LTE_MAX_SUBCARRIERS];
    uint8_t sequence[2 * LTE_SUBFRAME_SYMBOLS * LTE_MAX_SUBCARRIERS];
    int subcarriers[LTE_MAX_SUBCARRIERS];
};

/*
 * What earlier copies of the message left behind.
 *
 * A cell sends the same block every 20 ms, in four redundancy versions taken
 * in turn, assigned the same way each time. A receiver too weak to read any
 * one of them can add them up once it has read one control message, which says
 * where the block is and which half of the frames are the even ones. Which
 * version came first is not known, so all four are tried.
 *
 * It belongs to one cell. Zero it for another, or after a message is read.
 */
#define LTE_SIB1_GRID_SECONDS 0.001
#define LTE_SIB1_CODED_MAX (LTE_SIB1_MAX_BITS + 24 + 4)
struct lte_sib1_combine {
    int hits;                    /* subframes on the 10 ms grid so far */
    int misses;                  /* and off it, in a row */
    double last_seconds;         /* when the last one on it was on air */
    unsigned int frame;          /* 10 ms steps since the first */
    int votes;                   /* for the assignment below; 0 is none */
    unsigned int half;           /* which half of the frames it came in */
    struct lte_assignment assignment;
    int copies;                  /* added up since the assignment was found */
    float coded[4][3][LTE_SIB1_CODED_MAX];  /* by the version it began with */
};

/* A run of samples, and when the first of them was on air: any clock that does
   not jump will do, and only adding copies up reads it. */
struct lte_sib1_samples {
    const float *i, *q;
    size_t count;
    double rate;
    double started_at;
};

/* Other cells known to be on the carrier. */
#define LTE_SIB1_OTHERS 7
struct lte_sib1_others {
    int count;
    struct lte_control_config cell[LTE_SIB1_OTHERS];
};

/*
 * `frequency_offset_hz` is what the narrow phase measured, whole subcarriers
 * included, and has to be within 1 kHz. The rate may be more than the cell
 * needs. What cannot be read alone is added to `combine`, unless that is NULL.
 *
 * The strongest of `others`, when it is stronger than `cfg` and as wide, is read
 * first and taken out of the subframe. If it does not read, because it keeps
 * another time or sends nothing here, the subframe is read as if nobody were
 * known, which is what NULL is. Beside PCI 59 at 2640 MHz, 158 read in none of 27 looks of a
 * second without this and in the first subframe of each with it.
 *
 * Returns 1 when a block was read, 0 when not, -1 for a rate that does not
 * cover the cell.
 */
int lte_sib1_find(const struct lte_sib1_samples *in,
                  const struct lte_control_config *cfg,
                  const struct lte_sib1_others *others,
                  double frequency_offset_hz, struct lte_sib1_work *work,
                  struct lte_sib1_combine *combine,
                  struct lte_sib1_block *out);

/* The same from a subframe 5 already in `work`'s grid, on air at `seconds`,
   subcarrier 0 lowest and the unused middle one left out. Returns 1 or 0. */
int lte_sib1_from_grid(const struct lte_control_config *cfg, double seconds,
                       struct lte_sib1_work *work,
                       struct lte_sib1_combine *combine,
                       struct lte_sib1_block *out);

/*
 * The 1.92 MS/s copy of a whole-cell recording, long enough for the narrow
 * chain. That needs a whole subframe 0 and at 30.72 MS/s a sample block is
 * shorter than the half frame it comes round in, so blocks that follow on from
 * one another are joined.
 */
#define LTE_NARROW_ENOUGH 16384
struct lte_narrow_run {
    float i[LTE_SIB1_NARROW_MAX], q[LTE_SIB1_NARROW_MAX];
    size_t count;
    double ended_at;
    int taken;
};
/* Returns how many samples are ready in the run, or 0 for not enough yet. */
size_t lte_narrow_add(struct lte_narrow_run *run,
                      const struct lte_sib1_samples *in);

/* lte_crs_sequence() across the cell's whole width: 2 * prb values, the first
   on subcarrier *first and one every six after it. Returns how many, 0 when
   the symbol has none for that port. */
int lte_crs_wide(int pci, int prb, int slot, int symbol, int port, int *first,
                 float *real, float *imag);

#endif
