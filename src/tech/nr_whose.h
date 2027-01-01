#ifndef NR_WHOSE_H
#define NR_WHOSE_H

#include <stddef.h>

#include "tech/nr_scan.h"

/*
 * Whose the 5G cells of one look are: in what order their SIB1s are read, and
 * which are taken out of the samples for the ones under them.
 *
 * nr_sib1.h reads one of one cell, and nr_scan.h holds what a scan has found.
 * scripts/nr_sib1_probe.c has an order of its own, because it prints every
 * place it tried and reads again what has read.
 */

/* The most cells of one look. */
#define NR_WHOSE_CELLS_MAX 16

/* A look at NR_WIDE_RATE_HZ. What is taken out goes from these samples. */
struct nr_whose_look {
    float *i, *q;
    size_t pairs;
    double centre_hz;              /* where it was tuned */
    const double *references;      /* searched at, as offsets from that */
    int reference_count;
    double ended_at;
};

/* One cell asked once, for the record. */
struct nr_whose_asked {
    int pci;
    int places;                    /* where it may say how SIB1 is sent */
    int pointed;                   /* and did */
    int added;                     /* blocks that did not read, added up */
    int read;
    int removed;
};

/*
 * Ask each of `cells`, found in this look, whose it is, and put the answers on
 * `list`, where one whose broadcast read is added if it was not there. Any of
 * them may be under any other, since the search does not order them by level.
 * So what reads is taken out while another on its frequency has not, and a
 * cell that said whose it is in an earlier look is read again for that. Then
 * those left are asked once more; a third time read no more of what was
 * recorded.
 *
 * Returns how many times one was asked, each in `asked`.
 */
int nr_whose(const struct nr_whose_look *look, const struct nr_cell *cells,
             int count, struct nr_scan_list *list,
             struct nr_whose_asked asked[2 * NR_WHOSE_CELLS_MAX]);

#endif
