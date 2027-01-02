#ifndef LTE_VIEW_MODEL_H
#define LTE_VIEW_MODEL_H

#include <stdint.h>

#include "core/hertz.h"
#include "model/si_list.h"
#include "tech/lte_dsp.h"       /* the trace arrays and LTE_PORT_COUNT */
#include "tech/lte_findings.h"
#include "tech/lte_mib.h"
#include "tech/lte_scan.h"
#include "tech/lte_session.h"
#include "tech/lte_stats.h"
#include "tech/nr_scan.h"

/*
 * What the LTE screen says, as plain data (`web-visualization/07`). The last
 * and the largest of the decode views.
 *
 * Three things on that screen are decisions rather than readings, and all
 * three travel as values:
 *
 *  - **The statistics are a table of what each measurement *did***, not of
 *    what it says this block: smallest, mean and largest since the identity
 *    last changed. One reading cannot tell a marginal cell from a steady
 *    one, and the reset on a change of identity is load-bearing -- a
 *    carrier here alternates between two cells block to block, and an
 *    average across both would sit under a heading naming one of them.
 *  - **`lte_findings` is prose with its numbers attached**, already chosen
 *    by `lte_findings_from()`. One of its lines is a *refusal* and that is
 *    the point: a Doppler and a residual tuning error are one phase, so the
 *    drift measures the crystal with any motion buried inside it.
 *  - **`status` is the session's own sentence** for why a block produced
 *    nothing -- the common answer, that the receiver is not on LTE's
 *    1.92 MS/s grid (ADR-0014), is one a reader acts on.
 *
 * Takes the structs it reads rather than a `const struct app *`, so
 * `check-lte-view-model` links `-lm` alone.
 */

/* The band scan's rows travel too, as GSM's channel scan does: a scan needs
   a live receiver, and a live receiver is exactly who watches from
   elsewhere. */
#define LTE_VIEW_MODEL_FOUND LTE_SCAN_MAX_FOUND

/*
 * What the view cannot know about itself, gathered by the caller.
 *
 * `band_number` is here rather than read from `scan.band`, which is an
 * *index* into a table this module deliberately does not link, and
 * `scan_candidate_hz` for the same reason: turning an EARFCN into a
 * frequency lives in `lte_dsp.c`, and a view model that linked it would
 * bring the whole cell search with it.
 */
struct lte_view_context {
    hertz centre_hz;
    int band_number;            /* the picker's, 0 when none */
    /*
     * And the band the **tuning** is in, which is a different fact. The
     * header printed the picker's under a caption promising this one:
     * `--earfcn 3475` tunes 927.5 MHz in band 8 and it read "band 20",
     * because the buttons default to band 20 and nothing on screen
     * contradicted it -- the frequency beside it was right.
     */
    int tuned_band;
    const char *tuned_band_name;
    hertz scan_candidate_hz; /* where the sweep is now, 0 when idle */
    /* What a scan of the picker's band would cost, already worked out:
       how many channels, the first pass, and all of it. */
    int scan_channels;
    double scan_first_pass_seconds;
    double scan_all_seconds;
    int on_grid;                /* the receiver is at LTE's 1.92 MS/s */
    int receiver_mode;          /* a live receiver, not a capture */
    double now;                 /* monotonic_seconds(), for the two ages */
    /* The bands this receiver reaches (view_lte_bands()), none on a capture. */
    int bands[LTE_BANDS_MAX];
    int band_count;
    /* And the 5G ones (nr_view_bands()). */
    int nr_bands[NR_BANDS_MAX];
    int nr_band_count;
};

/* Six networks, the most a cell may list, each "268 / 001 (reserved), ". */
#define LTE_VIEW_MODEL_OPERATORS 160

/*
 * What a cell says about 5G: whether its operators offer it around here, from
 * System Information Block 2, and the frequencies in Block 24, or why there are
 * none to show. A cell says "offered" or nothing at all, so nothing here ever
 * says that there is no 5G.
 */
struct lte_view_nr {
    char offer[LTE_VIEW_MODEL_OPERATORS];
    const char *no_list;         /* empty when there is a list */
    int count;
    struct {
        double hz;
        char label[48];          /* "3620.64 MHz, band 78, 30 kHz" */
        const char *refused;     /* why the 5G tab cannot look there, or "" */
    } frequency[LTE_SI_NR_MAX];
};

/* A row of the scan's list. Until the cell has said whose it is, `operators`
   says why it has not, or "--" when the scan does not ask, and the last two
   are "--". */
struct lte_view_found {
    unsigned int earfcn;
    hertz frequency_hz;
    int pci;
    float pss;
    float sss_margin;
    int operators_read;
    char operators[LTE_VIEW_MODEL_OPERATORS];
    char tracking_area[12];
    char cell_identity[12];
    struct lte_view_nr nr;
};

/* A cell of the carrier tuned to. The operators are empty until it has been
   shown long enough to be asked. */
struct lte_view_here {
    int pci;
    int shown;                  /* the panels are about it */
    int picked;                 /* and will be until another is picked */
    char operators[LTE_VIEW_MODEL_OPERATORS];
};

struct lte_view_model {
    /* Where the receiver is, in the terms this screen uses. `earfcn` is 0
       when the tuning is not on the raster at all. */
    int earfcn;
    double centre_hz;
    /* The band the *picker* has selected, which is what the header names --
       not the band the tuning falls in. 0 when none is selected, which is the
       ordinary case on a capture. */
    int band;
    /* What the picker offers. */
    int bands[LTE_BANDS_MAX];
    int band_count;
    /* Whether the receiver is on LTE's own 1.92 MS/s grid (ADR-0014). Off
       it, nothing could have decoded, and `status` says so -- which is a
       different answer from "nothing is transmitting". */
    int on_grid;

    /* The funnel: blocks -> cells -> decoded -> confirmed. `decoded` is a
       broadcast whose parity passed; `confirmed` is one that also agreed
       with the pass before it, which is what repetition cannot fake. */
    unsigned long long blocks_seen, cells_found;
    unsigned long long mibs_decoded, mibs_confirmed;
    /*
     * And the one reading of that funnel a reader acts on: a cell is being
     * found and **none** of its broadcasts is confirmed, which is a
     * different fault from a channel with nothing on it. Two empty panels
     * look the same either way.
     */
    int funnel_warn;
    /* Why the last block produced nothing, when it produced nothing. */
    char status[160];
    /* The band the tuning is in, and how it is spoken of -- not the band
       the picker is showing. */
    int tuned_band;
    char tuned_band_name[40];

    /* The cell, from the primary and secondary sequences. */
    int cell_valid;
    int pci, n_id_1, n_id_2;
    int extended_cp;
    int subframe_sample;
    int second_half;
    double crystal_ppm;
    int crystal_subcarriers;
    double cell_age_seconds;
    /* The cell on the same signals that was taken out of the samples
       to measure this one, or empty. */
    char cell_under[96];

    /* Every cell of this carrier whose broadcast has been believed. */
    int here_count;
    struct lte_view_here here[LTE_SESSION_CARRIER_CELLS];

    /* What each measurement has done since the identity last changed. */
    int stats_valid;
    struct lte_cell_stats stats;

    /* The broadcast: what the cell says about itself. */
    int mib_valid;
    int bandwidth_rb;
    double bandwidth_mhz;
    char phich[48];             /* "normal, one sixth" -- one wording */
    int frame_number;
    int quarter;
    int antenna_ports;
    double mib_age_seconds;

    /*
     * Whose cell it is, from System Information Block 1. It belongs to the
     * identity above and is empty for any other, and `sib1_note` says what
     * there is instead: being read, or which of the ways it could not be.
     * `lte_cell_identity` is the network's 28-bit name for the cell and not
     * the physical identity, which repeats every few masts.
     */
    int sib1_valid;
    char operators[LTE_VIEW_MODEL_OPERATORS];
    int tracking_area;
    unsigned int lte_cell_identity;
    int barred;
    int sib1_band;              /* the band the cell says it is in */
    char sib1_note[160];
    int sib1_reading;           /* the rate is borrowed: nothing else updates */
    int sib1_can_read_again;
    struct lte_view_nr nr;
    struct si_list blocks;      /* all it broadcasts, and none until then */

    /* And what all of it adds up to, already worded. */
    struct lte_findings findings;

    /* The band scan. `running` with `total` is its progress; the rows are
       what it has found so far. */
    int scanning;
    int confirming;
    /* Whether a scan could be started at all -- a live receiver, since a
       capture holds one tuning. The panel's three-line hint about what the
       first pass tries is only worth drawing where somebody could press the
       button. */
    int receiver_scan_possible;
    int found_count;
    struct lte_view_found found[LTE_VIEW_MODEL_FOUND];
    /* Which found row the receiver is parked on, which the panel highlights --
       -1 when none, as `scan_select()` leaves it until a row is chosen. */
    int scan_selected;
    /* The two sentences the scan panel shows, chosen here: how far along the
       pass is, and why a scan ended early or, when nothing has been found,
       which of four reasons that is. "Nothing held up: every candidate failed its second look" and
       "A scan needs a live receiver" are different answers, and a reader who
       sees an empty table without them cannot tell them apart. */
    char scan_progress[96];
    char scan_note[128];
    /*
     * What pressing Scan would cost, worded once. Three hundred tunings is
     * not a thing to start without being told, and it is empty while a scan
     * is running or no band is picked.
     */
    char scan_cost[128];

    /* What the waterfall marker over this cell says, and whether there is
       one: empty until an identity has been found, because a marker is a
       claim that something is there. `marker_hz` is where it sits -- the
       tuning plus the cell's own frequency offset, so the mark follows the
       carrier and not the dial -- and is 0 while there is no label. */
    char marker_label[24];
    double marker_hz;

    /* -- The analysis charts behind "Show charts": the cell-search trace the
          window's charts read -- the PSS correlation, the SSS candidate
          scores, the channel across the broadcast's 72 subcarriers, the PBCH
          constellation -- and the antenna-port coherence. Computed by the cell
          search, so the server has them. Empty until a cell is found. -- */
    int trace_valid;
    int profile_count;
    float profile[LTE_TRACE_PROFILE];
    int candidate_count;
    int candidate_best;
    float candidate[LTE_N_ID_1_COUNT];
    int channel_count;
    float channel_db[LTE_PBCH_SUBCARRIERS];
    int element_count;
    float element_i[LTE_PBCH_RESOURCE_ELEMENTS];
    float element_q[LTE_PBCH_RESOURCE_ELEMENTS];
    /* Antenna-port coherence: how many ports the cell transmits on, as bars
       against a chance floor. From the session rather than the trace. */
    int port_coherence_valid;
    int port_count;
    float port_coherence[LTE_PORT_COUNT];
};

struct lte_view;

/* Fills `out`. Reads plain fields only -- no I/O. */
void lte_view_model_build(const struct lte_view *lte,
                          const struct lte_view_context *ctx,
                          struct lte_view_model *out);

#endif
