#ifndef LTE_SI_MESSAGE_H
#define LTE_SI_MESSAGE_H

#include <stddef.h>
#include <stdint.h>

#include "tech/lte_sib1_message.h"

/*
 * What an LTE cell says about 5G, in two of its system information blocks
 * (36.331 section 6.3.1). System Information Block 2 has a flag for each
 * operator, that 5G is offered around here. System Information Block 24 names
 * 5G frequencies a handset may move to.
 *
 * A message holds one block or several, and only some of them carry their
 * length. SIB2 is always first and is walked to its end; SIB24 has a length.
 * Between the two, one without a length ends the reading.
 */

#define LTE_SI_NR_MAX 8

struct lte_sib2 {
    /* Entries in the operators' order in SIB1. 0 when SIB2 has no such list,
       and then no operator says so. */
    int count;
    int nr_offered[LTE_PLMN_MAX];
};

struct lte_nr_frequency {
    double hz;                   /* of the synchronisation block */
    int band;                    /* the first it is in, or 0 when not said */
    int spacing_khz;             /* the synchronisation block's */
};

struct lte_sib24 {
    int count;
    struct lte_nr_frequency frequency[LTE_SI_NR_MAX];
};

struct lte_si_message {
    int has_sib2, has_sib24;
    struct lte_sib2 sib2;
    struct lte_sib24 sib24;
};

/* What became of looking for one of the two in a cell. */
enum lte_si_state {
    LTE_SI_UNASKED,          /* its SIB1 has not been read */
    LTE_SI_READING,
    LTE_SI_READ,
    LTE_SI_ABSENT,           /* the cell lists what it sends, without this */
    LTE_SI_UNLISTED,         /* the end of its list was not read */
    LTE_SI_MISSED            /* the cell lists it, and none was read */
};

struct lte_says_nr {
    enum lte_si_state offer_state;   /* SIB2 */
    enum lte_si_state list_state;    /* SIB24 */
    struct lte_sib2 sib2;
    struct lte_sib24 sib24;
};

/* Whether a state is the cell's own answer, and so not one to give up for a try
   that did not get as far. */
static inline int lte_si_answered(enum lte_si_state state) {
    return state == LTE_SI_READ || state == LTE_SI_ABSENT;
}

/* Take a later read of the same cell into what is kept of it. */
static inline void lte_says_nr_keep(struct lte_says_nr *kept,
                                    const struct lte_says_nr *now) {
    if (lte_si_answered(now->offer_state) ||
        (!lte_si_answered(kept->offer_state) &&
         now->offer_state != LTE_SI_READING)) {
        kept->offer_state = now->offer_state;
        kept->sib2 = now->sib2;
    }
    if (lte_si_answered(now->list_state) ||
        (!lte_si_answered(kept->list_state) &&
         now->list_state != LTE_SI_READING)) {
        kept->list_state = now->list_state;
        kept->sib24 = now->sib24;
    }
}

/* A state as one word, for a report a script reads. */
const char *lte_si_state_name(enum lte_si_state state);

/* What the cell says of its operators and 5G: "offered" or "not indicated",
   for each by name when they differ, or that it has not been read. It is never
   that there is no 5G, which a cell has no way to say. `who` is its SIB1. */
void lte_nr_offer(const struct lte_says_nr *nr,
                  const struct lte_sib1_message *who, char *out, size_t cap);

/* "3620.64 MHz, band 78, 30 kHz", without a band the cell does not name. */
void lte_nr_label(const struct lte_nr_frequency *f, char *out, size_t cap);

/* Why there is no list of 5G frequencies, or an empty string when there is. */
const char *lte_nr_no_list(const struct lte_says_nr *nr);

/* `bits`, one a byte, of a block whose parity passed. Returns 0 for one that is
   not a system information message or does not add up to one; a message with
   neither block is one, with neither set. */
int lte_si_parse(const uint8_t *bits, int count, struct lte_si_message *out);

#endif
