#include "tech/lte_sib1_session.h"

#include <string.h>

void lte_sib1_session_reset(struct lte_sib1_session *s) {
    if (s)
        memset(s, 0, sizeof(*s));
}

void lte_sib1_session_observe(struct lte_sib1_session *s,
                              const struct lte_session *narrow,
                              const struct lte_session_event *event) {
    if (!s || !narrow || !event || !event->cell_found)
        return;
    if (s->known && s->cell.pci != narrow->cell.pci)
        lte_sib1_session_reset(s);
    /*
     * Only this block's own confirmation will do. The session goes on holding
     * the last message it believed after the identity changes, so its
     * `mib_valid` can be another cell's.
     */
    if (event->message_confirmed && !narrow->cell.extended_cp) {
        s->known = 1;
        s->cell.pci = narrow->cell.pci;
        s->cell.prb = narrow->mib.bandwidth_prb;
        s->cell.ports = narrow->mib.antenna_ports;
        s->cell.phich_sixths = narrow->mib.phich_resource_sixths;
        s->cell.phich_extended = narrow->mib.phich_extended;
    }
    if (s->known)
        s->frequency_offset_hz = narrow->cell.frequency_offset_hz;
}

int lte_sib1_session_feed(struct lte_sib1_session *s, const float *i_samples,
                          const float *q_samples, size_t pair_count,
                          double sample_rate, struct lte_sib1_work *work) {
    struct lte_sib1_block block;
    int result;

    if (!s || !s->known || s->valid)
        return 0;
    result = lte_sib1_find(i_samples, q_samples, pair_count, sample_rate,
                           &s->cell, s->frequency_offset_hz, work, &block);
    if (result < 0)
        return 0;
    s->blocks_tried++;
    if (block.status == LTE_SIB1_BAD_PARITY)
        s->parity_failures++;
    if (result != 1 ||
        !lte_sib1_parse(block.bits, block.bit_count, &s->message))
        return 0;
    s->valid = 1;
    return 1;
}
