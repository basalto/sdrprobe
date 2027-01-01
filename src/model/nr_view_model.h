#ifndef NR_VIEW_MODEL_H
#define NR_VIEW_MODEL_H

#include <stddef.h>
#include <stdint.h>

#include "model/si_list.h"
#include "tech/nr_scan_session.h"
#include "tech/nr_watch.h"

/*
 * What the 5G screen says, as plain data: the band scan, and the cells it has
 * found so far with whose they are.
 *
 * A cell's tracking area and cell identity name a mast. They are for the page
 * and for nothing that gets kept: not a log, not a committed picture.
 */

/* What the view cannot know about itself, gathered by the caller. */
struct nr_view_context {
    const struct nr_band *band;  /* the one Scan walks */
    double centre_hz;
    int receiver_mode;           /* a live receiver, not a capture */
    int can_start;               /* nr_scan_can_start() */
    int can_ask_sib1;            /* nr_scan_can_ask_sib1() */
    int band_count;              /* nr_view_bands() */
    int bands[NR_BANDS_MAX];
    int elsewhere, starved;      /* of the cell being watched: app.h */
};

/* Each network a cell may list is "268-001 (reserved), ", with 24 bits of
   tracking area and 36 of cell identity. */
#define NR_VIEW_MODEL_OPERATORS (NR_PLMN_MAX * 20 + 1)
#define NR_VIEW_MODEL_AREAS (NR_PLMN_MAX * 10 + 1)
#define NR_VIEW_MODEL_IDENTITIES (NR_PLMN_MAX * 13 + 1)
#define NR_VIEW_MODEL_SIB1 160
/* As many as one tuning has room for. */
#define NR_VIEW_MODEL_MARKS NR_SCAN_PER_TUNING

/* The rest of what is known of a cell, a line each and always all of them.
   nr_view_fact_name() is what each is called. What the cell says comes first,
   NR_FACTS_SAID of them, and then how it is heard. */
enum nr_view_fact {
    NR_FACT_BAND,
    NR_FACT_BARRED,
    NR_FACT_NEIGHBOURS,
    NR_FACT_FRAME,
    NR_FACT_BLOCK_INDEX,
    NR_FACT_SIB1,            /* whether this block has one */
    NR_FACT_SIB1_CHANNEL,
    NR_FACT_SIB1_CONTROL,
    NR_FACT_BLOCK_OFFSET,
    NR_FACT_SEQUENCES,           /* the first that it does not say */
    NR_FACT_READS,
    NR_FACT_NEXT_SSS,
    NR_FACT_FREQUENCY_OFFSET,
    NR_FACT_COUNT
};
#define NR_FACTS_SAID NR_FACT_SEQUENCES

static inline const char *nr_view_fact_name(enum nr_view_fact fact) {
    switch (fact) {
    case NR_FACT_BAND:             return "Band the cell names";
    case NR_FACT_BARRED:           return "Cell barred";
    case NR_FACT_NEIGHBOURS:       return "If barred, neighbours";
    case NR_FACT_READS:            return "Broadcasts read";
    case NR_FACT_FRAME:            return "Frame number then";
    case NR_FACT_BLOCK_INDEX:      return "Block index";
    case NR_FACT_SIB1:             return "SIB1";
    case NR_FACT_SIB1_CHANNEL:     return "SIB1 channel";
    case NR_FACT_SIB1_CONTROL:     return "SIB1 control";
    case NR_FACT_BLOCK_OFFSET:     return "Subcarrier offset";
    case NR_FACT_SEQUENCES:        return "N_ID_1 / N_ID_2";
    case NR_FACT_NEXT_SSS:         return "Next best SSS";
    case NR_FACT_FREQUENCY_OFFSET: return "Frequency offset";
    case NR_FACT_COUNT:            break;
    }
    return "";
}

struct nr_view_cell {
    int entry;                   /* in the scan's list: what `nr cell` takes */
    int watched;                 /* the receiver is on this one */
    double hz;                   /* of its synchronisation block */
    int pci;
    double pss, sss;             /* 0 to 1, from the strongest look at it */
    char broadcast[32];          /* what came of its broadcast */
    /* Its operators, or why there is none, and which of the two it is. */
    int operators_read;
    char operators[NR_VIEW_MODEL_OPERATORS];
    /* One value when its networks share it, else one each in their order.
       "none" is a cell that was read and gives no tracking area. */
    char tracking_areas[NR_VIEW_MODEL_AREAS];
    char cell_identities[NR_VIEW_MODEL_IDENTITIES];
    /* Whether its subcarrier offset points to a SIB1, and what that means. */
    char sib1_says[NR_VIEW_MODEL_SIB1];
    char fact[NR_FACT_COUNT][32];
    struct si_list blocks;       /* all it sends, and none until SIB1 reads */
};

/* One number of the cell being watched: now, and over the run. */
struct nr_view_measure {
    const char *name;
    char now[16], min[16], mean[16], max[16];
};

/* A mark over the waterfall: one frequency, and every cell on it. */
struct nr_view_mark {
    double hz;
    char label[48];
};

struct nr_view_model {
    int band;
    int band_count;              /* to choose from; none for a recording */
    int bands[NR_BANDS_MAX];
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
    /* The cell being watched, if there is one. */
    char watch_note[160];
    char other_note[160];        /* the same for any other cell */
    struct nr_view_measure measure[NR_STAT_COUNT];
    struct nr_measure chart;     /* for its charts, when `valid` */
};

/* Fills `out`. Reads plain fields only -- no I/O. */
void nr_view_model_build(const struct nr_scan_session *scan,
                         const struct nr_watch *watch,
                         const struct nr_view_context *ctx,
                         struct nr_view_model *out);

#endif
