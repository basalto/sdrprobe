#include "tech/nr_whose.h"

#include "tech/nr_sib1.h"

/* Every direction of every other frame. */
#define CONTROL_LOOKS 80

/* What `cell` says in SIB1, if this look holds one that reads, alone or with
   those before it. With `remove` every one that reads goes out of the look's
   samples, for the cells under it. */
static int read_sib1(const struct nr_whose_look *look,
                     const struct nr_cell *cell, struct nr_shared_sum *sum,
                     int remove, struct nr_sib1_message *out,
                     struct nr_whose_asked *asked) {
    static struct nr_control_look places[CONTROL_LOOKS];
    static struct nr_sib1_block block;
    int k;

    asked->pci = cell->pci;
    asked->pointed = asked->removed = asked->read = 0;
    asked->places = nr_control_find(look->i, look->q, look->pairs, cell,
                                    places, CONTROL_LOOKS);
    for (k = 0; k < asked->places && (remove || !asked->read); k++) {
        if (!places[k].read)
            continue;
        asked->pointed++;
        if (nr_sib1_read(look->i, look->q, look->pairs, look->centre_hz, cell,
                         &places[k], sum, &block) != 1)
            continue;
        if (!asked->read)
            asked->read = nr_sib1_parse(block.bits, block.count, out);
        if (remove && !nr_sib1_remove(look->i, look->q, look->pairs, cell,
                                      &places[k], &block))
            asked->removed++;
    }
    asked->added = sum->count;
    return asked->read;
}

/* Whether another cell of a look, on the frequency of `known[k]`, has a SIB1
   still to be read. */
static int another_wanted(struct nr_found_cell *const *known, int count,
                          int k) {
    int n;

    for (n = 0; n < count; n++)
        if (n != k && known[n] && known[n]->gscn == known[k]->gscn &&
            nr_scan_sib1_wanted(known[n]))
            return 1;
    return 0;
}

int nr_whose(const struct nr_whose_look *look, const struct nr_cell *cells,
             int count, struct nr_scan_list *list,
             struct nr_whose_asked asked[2 * NR_WHOSE_CELLS_MAX]) {
    struct nr_found_cell *known[NR_WHOSE_CELLS_MAX];
    int k, again, taken = 0, times = 0;

    if (count > NR_WHOSE_CELLS_MAX)
        count = NR_WHOSE_CELLS_MAX;
    for (k = 0; k < look->reference_count; k++)
        nr_scan_sib1_looked(
            list, nr_gscn_at(look->centre_hz + look->references[k]),
            look->ended_at);
    for (k = 0; k < count; k++)
        known[k] = nr_scan_sib1_cell(
            list, nr_gscn_at(look->centre_hz + cells[k].reference_hz),
            &cells[k]);
    for (again = 0; again < 2 && (!again || taken); again++)
        for (k = 0; k < count; k++) {
            struct nr_sib1_message said;
            int wanted = known[k] && nr_scan_sib1_wanted(known[k]);
            int over = known[k] && another_wanted(known, count, k);

            if (!wanted && (again || !over || !known[k]->sib1.plmn_count))
                continue;
            if (!read_sib1(look, &cells[k], &known[k]->heard, over, &said,
                           &asked[times++]))
                continue;
            taken |= over;
            if (wanted)
                known[k]->sib1 = said;
        }
    return times;
}
