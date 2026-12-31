#ifndef SI_SCHEDULE_H
#define SI_SCHEDULE_H

#include <stddef.h>
#include <stdint.h>

/*
 * Which system information blocks a cell says it has, and when it sends them.
 * System Information Block 1 lists them, in LTE and in 5G alike: messages,
 * each with a period and the blocks it carries.
 *
 * A 5G cell may list a message and not send it: a handset has to ask for it
 * first. An LTE cell sends every one it lists, and its list has nowhere to say
 * otherwise.
 */

#define SI_BLOCKS_MAX 32

struct si_block {
    int type;                /* 3 for SIB3; 0 for one this does not know */
    char letter;             /* SIB26a's, or 0 */
    int message;             /* which message carries it, from 1 */
    int period_ms;
    int on_demand;
};

struct si_schedule {
    int read;                /* the list was read to its end */
    int more;                /* the cell goes on to later additions, unread */
    int window;              /* how long a message may take to come: in ms for
                                LTE, in slots for 5G */
    int messages;
    int count;
    struct si_block block[SI_BLOCKS_MAX];
};

static inline void si_schedule_add(struct si_schedule *s, int type, char letter,
                                   int message, int period_ms, int on_demand) {
    struct si_block *b;

    if (s->count == SI_BLOCKS_MAX) {
        s->more = 1;
        return;
    }
    b = &s->block[s->count++];
    b->type = type;
    b->letter = letter;
    b->message = message;
    b->period_ms = period_ms;
    b->on_demand = on_demand;
}

/* The block of this type, or NULL when the cell lists none. */
static inline const struct si_block *
si_schedule_find(const struct si_schedule *s, int type) {
    int i;

    for (i = 0; i < s->count; i++)
        if (s->block[i].type == type && !s->block[i].letter)
            return &s->block[i];
    return NULL;
}

/*
 * Where an LTE message may come: `out` is 1 for each of the subframes of eight
 * frames that is in its window, 0 to 79. The windows of a cell's messages
 * follow one another, and a message of a longer period than eight frames is in
 * one stretch out of several. Subframe 5 of an even frame is SIB1's (36.331
 * section 5.2.3).
 */
#define LTE_SI_SUBFRAMES 80
void lte_si_windows(const struct si_schedule *s, int message,
                    uint8_t out[LTE_SI_SUBFRAMES]);

/* What is in a block, field by field where there are few (36.331 and 38.331,
   section 6.3.1). */
const char *lte_si_holds(int type, char letter);
const char *nr_si_holds(int type);

#endif
