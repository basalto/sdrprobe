#include "check.h"

#include "tech/lte_sib1_session.h"

/*
 * When SIB1 is looked for and whose it is called. The finder and the reader
 * are stand-ins here: they have suites of their own, and what is asked is
 * which blocks reach them and with what cell.
 */

static struct lte_control_config asked_cell;
static double asked_offset;
static int asked, answer, parses;
static enum lte_sib1_status answer_status;

int lte_sib1_find(const float *i_samples, const float *q_samples,
                  size_t pair_count, double sample_rate,
                  const struct lte_control_config *cfg,
                  double frequency_offset_hz, struct lte_sib1_work *work,
                  struct lte_sib1_block *out) {
    (void)i_samples; (void)q_samples; (void)pair_count; (void)sample_rate;
    (void)work;
    asked++;
    asked_cell = *cfg;
    asked_offset = frequency_offset_hz;
    memset(out, 0, sizeof(*out));
    out->status = answer_status;
    return answer;
}

int lte_sib1_parse(const uint8_t *bits, int count,
                   struct lte_sib1_message *out) {
    (void)bits; (void)count;
    memset(out, 0, sizeof(*out));
    out->band = 20;
    return parses;
}

static void set_answer(int result, enum lte_sib1_status status, int parse) {
    asked = 0;
    answer = result;
    answer_status = status;
    parses = parse;
}

/* One block of the narrow chain: a cell, and perhaps its broadcast. */
static void observe(struct lte_sib1_session *s, int pci, double offset,
                    int confirmed) {
    static struct lte_session narrow;
    struct lte_session_event event;

    memset(&event, 0, sizeof(event));
    event.cell_found = 1;
    event.message_confirmed = confirmed;
    narrow.cell.pci = pci;
    narrow.cell.frequency_offset_hz = offset;
    if (confirmed) {
        narrow.mib_valid = 1;
        narrow.mib.bandwidth_prb = 50;
        narrow.mib.antenna_ports = 2;
        narrow.mib.phich_resource_sixths = 6;
        narrow.mib.phich_extended = 1;
    }
    lte_sib1_session_observe(s, &narrow, &event);
}

static int feed(struct lte_sib1_session *s) {
    static const float samples[1];
    return lte_sib1_session_feed(s, samples, samples, 1, 15.36e6, NULL);
}

static void test_waits_for_the_broadcast(void) {
    struct lte_sib1_session s;

    lte_sib1_session_reset(&s);
    set_answer(1, LTE_SIB1_READ, 1);
    check_int("nothing found yet", feed(&s), 0);
    observe(&s, 7, 100.0, 0);
    check_int("a cell alone does not say how wide it is", feed(&s), 0);
    check_int("so nothing was looked for", asked, 0);
    observe(&s, 7, 200.0, 1);
    check_int("read", feed(&s), 1);
    check_int("this cell", asked_cell.pci, 7);
    check_int("its width", asked_cell.prb, 50);
    check_int("its ports", asked_cell.ports, 2);
    check_int("its acknowledgement channel", asked_cell.phich_sixths, 6);
    check_int("and where that is", asked_cell.phich_extended, 1);
    check_close("its offset", asked_offset, 200.0, 0.0);
    check_int("kept", s.valid, 1);
    check_int("the message", s.message.band, 20);
}

static void test_one_read_a_cell(void) {
    struct lte_sib1_session s;

    lte_sib1_session_reset(&s);
    set_answer(0, LTE_SIB1_NO_MESSAGE, 1);
    observe(&s, 7, 0.0, 1);
    check_int("an odd frame", feed(&s), 0);
    answer_status = LTE_SIB1_BAD_PARITY;
    check_int("a bad block", feed(&s), 0);
    observe(&s, 7, 50.0, 0);
    set_answer(1, LTE_SIB1_READ, 1);
    check_int("then a good one", feed(&s), 1);
    check_close("at the latest offset", asked_offset, 50.0, 0.0);
    check_int("blocks tried", (long)s.blocks_tried, 3);
    check_int("bad ones", (long)s.parity_failures, 1);
    observe(&s, 7, 0.0, 1);
    check_int("already read", feed(&s), 0);
    check_int("and not looked for again", asked, 1);
}

static void test_another_cell_forgets_the_first(void) {
    struct lte_sib1_session s;

    lte_sib1_session_reset(&s);
    set_answer(1, LTE_SIB1_READ, 1);
    observe(&s, 7, 0.0, 1);
    feed(&s);
    /* The narrow session still holds cell 7's broadcast at this point. */
    observe(&s, 8, 0.0, 0);
    check_int("the first cell's message is gone", s.valid, 0);
    check_int("and the second is not known by its broadcast", s.known, 0);
    check_int("so not read", feed(&s), 0);
    observe(&s, 8, 0.0, 1);
    check_int("until its own", feed(&s), 1);
    check_int("under its own identity", asked_cell.pci, 8);
}

static void test_what_is_not_an_answer(void) {
    struct lte_sib1_session s;

    lte_sib1_session_reset(&s);
    observe(&s, 7, 0.0, 1);
    set_answer(-1, LTE_SIB1_NO_SUBFRAME, 1);
    check_int("a rate that does not cover the cell", feed(&s), 0);
    check_int("is not a try", (long)s.blocks_tried, 0);
    set_answer(1, LTE_SIB1_READ, 0);
    check_int("a good block that is another message", feed(&s), 0);
    check_int("is not kept", s.valid, 0);
}

int main(void) {
    test_waits_for_the_broadcast();
    test_one_read_a_cell();
    test_another_cell_forgets_the_first();
    test_what_is_not_an_answer();
    return check_report("LTE SIB1: when it is looked for, and whose it is");
}
