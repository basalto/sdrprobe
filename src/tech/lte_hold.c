#include "tech/lte_hold.h"

#include <stdlib.h>
#include <string.h>

void lte_hold_reset(struct lte_hold *h) {
    if (h)
        memset(h, 0, sizeof(*h));
}

void lte_hold_begin(struct lte_hold *h, const struct lte_place *place) {
    if (!h || !place || !place->known)
        return;
    /* A receiver reads one request back a hertz or two apart at two sample
       rates. Half LTE's 100 kHz raster is another carrier. */
    if (llabs((long long)h->carrier_hz - (long long)place->carrier_hz) >=
        50000) {
        lte_hold_reset(h);
        h->carrier_hz = place->carrier_hz;
    }
}

static struct lte_held *held_cell(struct lte_hold *h, int pci) {
    int i;

    for (i = 0; i < h->count; i++)
        if (h->cells[i].cell.pci == pci)
            return &h->cells[i];
    return NULL;
}

static void put(struct lte_held *held, const struct lte_place *place,
                const struct lte_cell *cell) {
    held->cell = *cell;
    held->placed = place && place->known;
    if (held->placed)
        held->frame_at = place->first_pair + cell->subframe0_start;
}

void lte_hold_seen(struct lte_hold *h, const struct lte_place *place,
                   const struct lte_cell *cell) {
    struct lte_held *held = h && cell ? held_cell(h, cell->pci) : NULL;

    if (held)
        put(held, place, cell);
}

int lte_hold_read(struct lte_hold *h, const struct lte_place *place,
                  const struct lte_cell *cell, const struct lte_mib *mib) {
    struct lte_held *held;
    int agrees;

    if (!h || !cell || !mib)
        return 0;
    held = held_cell(h, cell->pci);
    if (!held) {
        if (h->count == LTE_HOLD_CELLS) {
            memmove(&h->cells[0], &h->cells[1],
                    (LTE_HOLD_CELLS - 1) * sizeof(h->cells[0]));
            h->count--;
        }
        held = &h->cells[h->count++];
        memset(held, 0, sizeof(*held));
    }
    put(held, place, cell);
    held->unread = 0;
    agrees = lte_mib_repeat_observe(&held->repeat, mib);
    if (agrees)
        held->believed = 1;
    return agrees;
}

int lte_hold_believes(const struct lte_hold *h, int pci) {
    int i;

    for (i = 0; h && i < h->count; i++)
        if (h->cells[i].cell.pci == pci)
            return h->cells[i].believed;
    return 0;
}

void lte_hold_unread(struct lte_hold *h, int pci) {
    struct lte_held *held = h ? held_cell(h, pci) : NULL;

    if (!held || !held->repeat.have_previous)
        return;
    if (++held->unread >= (held->believed ? LTE_HOLD_UNREAD_BLOCKS
                                          : LTE_HOLD_TRIAL_BLOCKS)) {
        held->believed = 0;
        lte_mib_repeat_reset(&held->repeat);
    }
}

/* The held cell in this block, or 0 when it is not there to be found. */
static int recall_one(struct lte_held *held,
                      const struct lte_hold_block *block,
                      struct lte_cell *out) {
    uint64_t first_pair = block->place.first_pair, since, into;
    double window;

    if (!held->repeat.have_previous || !held->placed)
        return 0;
    /* Frames are counted forwards only: a stream that went back is a new one. */
    if (first_pair + block->pair_count < held->frame_at) {
        held->placed = 0;
        return 0;
    }
    since = first_pair > held->frame_at ? first_pair - held->frame_at : 0;
    window = LTE_HOLD_WINDOW + LTE_HOLD_DRIFT * (double)since;
    if (window > LTE_HOLD_WINDOW_MAX) {
        held->placed = 0;
        return 0;
    }
    /* Where in the block one of its frames begins. */
    into = first_pair >= held->frame_at
               ? (LTE_FRAME_SAMPLES - since % LTE_FRAME_SAMPLES) %
                     LTE_FRAME_SAMPLES
               : held->frame_at - first_pair;
    if (lte_cell_measure_at(block->i_samples, block->q_samples,
                            block->pair_count, block->sample_rate_hz,
                            &held->cell, (size_t)into, (int)window, out,
                            NULL) != 1)
        return 0;
    put(held, &block->place, out);
    return 1;
}

static int comes_first(const struct lte_hold *h, const struct lte_cell *a,
                       const struct lte_cell *b) {
    int believed_a = lte_hold_believes(h, a->pci);
    int believed_b = lte_hold_believes(h, b->pci);

    if (believed_a != believed_b)
        return believed_a;
    return a->pss_correlation > b->pss_correlation;
}

int lte_hold_recall(struct lte_hold *h, const struct lte_hold_block *block,
                    const struct lte_cell *known, int known_count,
                    struct lte_cell *out, int max) {
    int count = 0, i, k;

    if (!h || !block || !block->place.known || !out)
        return 0;
    for (i = 0; i < h->count; i++) {
        struct lte_cell cell;

        for (k = 0; k < known_count; k++)
            if (known[k].pci == h->cells[i].cell.pci)
                break;
        if (k < known_count || !recall_one(&h->cells[i], block, &cell))
            continue;
        for (k = count; k > 0 && comes_first(h, &cell, &out[k - 1]); k--)
            if (k < max)
                out[k] = out[k - 1];
        if (k < max)
            out[k] = cell;
        if (count < max)
            count++;
    }
    return count;
}

int lte_hold_find(struct lte_hold *h, const struct lte_hold_block *block,
                  int pci, struct lte_cell *out) {
    struct lte_held *held = h ? held_cell(h, pci) : NULL;

    return held && block && block->place.known && out &&
           recall_one(held, block, out);
}
