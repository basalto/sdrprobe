#ifndef NR_VIEW_MODEL_H
#define NR_VIEW_MODEL_H

#include <stddef.h>
#include <stdint.h>

#include "tech/nr_scan.h"

/*
 * What the 5G screen says, as plain data: the band scan, and the cells it has
 * found so far with whose they are.
 *
 * A cell's tracking area and cell identity are not here. They name a mast,
 * and everything here goes to a page.
 */

/* What the view cannot know about itself, gathered by the caller. */
struct nr_view_context {
    const struct nr_band *band;  /* the one Scan walks */
    double centre_hz;
    int receiver_mode;           /* a live receiver, not a capture */
    int can_start;               /* nr_scan_can_start() */
    int can_ask_sib1;            /* nr_scan_can_ask_sib1() */
};

/* Each network a cell may list is "268-001, ". */
#define NR_VIEW_MODEL_OPERATORS (NR_PLMN_MAX * 9 + 1)
/* As many as one tuning has room for. */
#define NR_VIEW_MODEL_MARKS NR_SCAN_PER_TUNING

struct nr_view_cell {
    double hz;                   /* of its synchronisation block */
    int pci;
    double pss, sss;             /* 0 to 1, from the strongest look at it */
    char broadcast[32];          /* what came of its broadcast */
    /* Its operators, or why there is none, and which of the two it is. */
    int operators_read;
    char operators[NR_VIEW_MODEL_OPERATORS];
};

/* A mark over the waterfall: one frequency, and every cell on it. */
struct nr_view_mark {
    double hz;
    char label[48];
};

struct nr_view_model {
    int band;
    double lower_hz, upper_hz;   /* where that band has blocks */
    int can_start;
    int scanning;
    int ended_badly;             /* `note` is why, and worth a colour */
    /* Where a running scan is, or what there is to say when none runs. */
    char note[240];
    int cell_count;
    struct nr_view_cell cell[NR_SCAN_MAX_FOUND];   /* by frequency, and the
                                                      strongest first */
    int mark_count;
    struct nr_view_mark mark[NR_VIEW_MODEL_MARKS];
};

/* Fills `out`. Reads plain fields only -- no I/O. */
void nr_view_model_build(const struct nr_band_scan *scan,
                         const struct nr_view_context *ctx,
                         struct nr_view_model *out);

#endif
