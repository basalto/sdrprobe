#ifndef NR_WATCH_H
#define NR_WATCH_H

#include <string.h>

#include "tech/lte_stats.h"
#include "tech/nr_scan.h"

/*
 * One cell a 5G scan found, looked at again and again: what each look says of
 * it, and what those did over the run. No receiver.
 */

enum nr_watch_stat {
    NR_STAT_OFFSET_KHZ,      /* from its reference */
    NR_STAT_PSS,
    NR_STAT_SSS,
    NR_STAT_LEVEL_DBFS,
    NR_STAT_SNR_DB,
    NR_STAT_READS,           /* the broadcasts read, in percent of those sent */
    NR_STAT_COUNT
};

struct nr_watch {
    int gscn, pci;           /* the cell, or a gscn of 0 for none */
    int spacing_khz;
    int looks, heard;        /* and in how many of them it was found */
    int here;                /* whether the last was one of those */
    int block;               /* and which of its blocks that was in */
    struct nr_measure measure;               /* the last that heard it */
    float now[NR_STAT_COUNT];                /* and its numbers */
    struct lte_stat stat[NR_STAT_COUNT];
};

/* Follow this one from here on, and forget the last. */
static inline void nr_watch_follow(struct nr_watch *w,
                                   const struct nr_found_cell *found) {
    memset(w, 0, sizeof(*w));
    w->gscn = found->gscn;
    w->pci = found->cell.pci;
    w->spacing_khz = found->cell.spacing_khz;
}

/* Start the run over on the same cell. */
static inline void nr_watch_restart(struct nr_watch *w) {
    struct nr_watch same = { .gscn = w->gscn, .pci = w->pci,
                             .spacing_khz = w->spacing_khz };

    *w = same;
}

/* Whether the last look that heard it has a number for this. A block can be
   found and still not be measured. */
static inline int nr_watch_has(const struct nr_watch *w,
                               enum nr_watch_stat which) {
    return w->heard && (w->measure.valid || (which != NR_STAT_LEVEL_DBFS &&
                                             which != NR_STAT_SNR_DB));
}

/* A look that did not find it. */
static inline void nr_watch_missed(struct nr_watch *w) {
    w->looks++;
    w->here = 0;
}

/* One that did, with its broadcast tried and `w->measure` made of it. */
static inline void nr_watch_heard(struct nr_watch *w,
                                  const struct nr_cell *cell) {
    const float *fit = w->measure.index_fit;
    int k, best = 0;

    /* A cell sends its blocks in different directions, and one may arrive
       ten times as strong as the next. A look is at the one it found. */
    for (k = 1; k < NR_MIB_BLOCKS; k++)
        if (fit[k] > fit[best])
            best = k;
    w->block = best % nr_block_count(w->spacing_khz);
    w->looks++;
    w->heard++;
    w->here = 1;
    w->now[NR_STAT_OFFSET_KHZ] = (float)(cell->offset_hz / 1e3);
    w->now[NR_STAT_PSS] = cell->pss;
    w->now[NR_STAT_SSS] = cell->sss;
    w->now[NR_STAT_LEVEL_DBFS] = w->measure.level_dbfs;
    w->now[NR_STAT_SNR_DB] = w->measure.snr_db;
    w->now[NR_STAT_READS] =
        cell->periods ? 100.0f * (float)cell->reads / (float)cell->periods
                      : 0.0f;
    for (k = 0; k < NR_STAT_COUNT; k++)
        if (nr_watch_has(w, (enum nr_watch_stat)k))
            lte_stat_add(&w->stat[k], w->now[k]);
}

#endif
