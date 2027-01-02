#ifndef DECODE_REPORT_H
#define DECODE_REPORT_H

#include <stdint.h>

#include "core/hertz.h"
#include "runtime/app.h"

/*
 * `--decode`: a block to the decoder asked for, and a line for each new thing it
 * read. It feeds the decoder through the same `update_*()` a browser's view
 * does, and prints what that says it found.
 */

/* What has been printed already. A station, a network or a cell is heard in
   every block, and a line each time would bury what changes. */
struct decode_report {
    int tetra_complained;
    int fm_station_said;
    uint16_t fm_pi;
    char fm_name[9];
    char fm_text[65];
    int lte_pci;                        /* -1 for none: 0 is a real cell */
    uint8_t lte_here[LTE_PCI_COUNT];    /* and the carrier's others */
    hertz lte_here_hz;
};

void decode_report_begin(struct decode_report *r);
void decode_report_block(struct app *app, double now, enum decode_kind decoder,
                         struct decode_report *r);
/* The run is over: what was still being waited for. */
void decode_report_end(struct app *app, enum decode_kind decoder);

#endif /* DECODE_REPORT_H */
