#ifndef SI_LIST_H
#define SI_LIST_H

#include <stdio.h>
#include <string.h>

#include "tech/si_schedule.h"

/*
 * A cell's system information blocks as a list to show, for LTE and 5G alike:
 * what each is called, which message brings it and how often, whether it is
 * sent or has to be asked for, and what is in it. SIB1 is the first row, since
 * it is where the others are listed.
 */

struct si_list_row {
    char name[8];                /* "SIB3" */
    char message[8];             /* "2", or "--" for SIB1, which has none */
    char every[16];
    const char *sent;
    int on_demand;
    const char *holds;
};

struct si_list {
    int count;                   /* 0 until SIB1 has been read */
    struct si_list_row row[SI_BLOCKS_MAX + 1];
    char note[200];
};

/* Before SIB1 has been read. */
static inline void si_list_unread(struct si_list *out) {
    out->count = 0;
    snprintf(out->note, sizeof(out->note),
             "The list is in SIB1, which has not been read.");
}

static inline void si_list_build(const struct si_schedule *s, int is_nr,
                                 struct si_list *out) {
    struct si_list_row *row = &out->row[0];
    const char *more = "";
    int i, asked = 0;

    memset(out, 0, sizeof(*out));
    snprintf(row->name, sizeof(row->name), "SIB1");
    snprintf(row->message, sizeof(row->message), "--");
    /* 5G lets a cell repeat it oftener than this. */
    snprintf(row->every, sizeof(row->every), is_nr ? "160 ms" : "20 ms");
    row->sent = "broadcast";
    row->holds = is_nr ? nr_si_holds(1) : lte_si_holds(1, 0);
    out->count = 1;
    for (i = 0; i < s->count; i++) {
        const struct si_block *b = &s->block[i];

        row = &out->row[out->count++];
        if (b->type)
            snprintf(row->name, sizeof(row->name), "SIB%d%.1s", b->type,
                     b->letter ? &b->letter : "");
        else
            snprintf(row->name, sizeof(row->name), "?");
        snprintf(row->message, sizeof(row->message), "%d", b->message);
        snprintf(row->every, sizeof(row->every), "%d ms", b->period_ms);
        row->on_demand = b->on_demand;
        row->sent = b->on_demand ? "on demand" : "broadcast";
        row->holds = is_nr ? nr_si_holds(b->type)
                           : lte_si_holds(b->type, b->letter);
        asked += b->on_demand;
    }
    if (!s->read) {
        snprintf(out->note, sizeof(out->note),
                 "Its list of the other blocks did not read.");
        return;
    }
    if (s->more)
        more = is_nr ? " SIB15 and later would be listed in a part that is "
                       "not read here."
                     : " Its list goes on in a part that did not read.";
    if (!s->count)
        snprintf(out->note, sizeof(out->note), "It lists no other block.%s",
                 more);
    else if (!is_nr)
        snprintf(out->note, sizeof(out->note), "Each message has %d ms to come "
                 "in. LTE has no blocks on demand.%s", s->window, more);
    else
        snprintf(out->note, sizeof(out->note), "Each message has %d slots to "
                 "come in. %s%s", s->window,
                 asked ? "A phone has to ask for those on demand."
                       : "None is on demand.", more);
}

#endif
