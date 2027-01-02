#include "runtime/wifi_listen.h"

#include <stdlib.h>

#include "core/sdr_dsp.h"
#include "runtime/acquisition.h"

#define PIECES 8
#define BEHIND_PAIRS ((uint64_t)(WIFI_BEHIND_SECONDS * WIFI_RATE_HZ))

struct wifi_listen {
    int started;
    uint64_t position;
    /* A stream position and when it was received. The rest are counted from
       it, since a block arrives a few milliseconds early or late. */
    uint64_t anchor;
    double anchor_seconds;
    unsigned char raw[SAMPLE_BLOCK_BYTES_MAX];
    float i[SAMPLE_BLOCK_PAIRS], q[SAMPLE_BLOCK_PAIRS];
    float magnitude[SAMPLE_BLOCK_PAIRS];
};

struct wifi_listen *wifi_listen_make(void) {
    return calloc(1, sizeof(struct wifi_listen));
}

void wifi_listen_free(struct wifi_listen *l) {
    free(l);
}

void wifi_listen_restart(struct wifi_listen *l) {
    l->started = 0;
    l->position = 0;
}

static void set_clock(struct wifi_listen *l, uint64_t end, double now) {
    l->anchor = l->position;
    l->anchor_seconds = now - (double)(end - l->position) / WIFI_RATE_HZ;
}

/* The ring had not got what follows on. Written over is time passed by; a
   break is samples that never came. */
static void note_jump(struct wifi_listen *l, struct wifi_session *session,
                      uint64_t before, uint64_t end, double now) {
    if (l->position < before || l->position - before >= ACQUISITION_BREAK_PAIRS) {
        wifi_session_gap(session);
        set_clock(l, end, now);
    } else {
        wifi_session_skipped(session, l->position - before);
    }
}

size_t wifi_listen_step(struct wifi_listen *l, struct iq_ring *ring,
                        const struct device_profile *profile,
                        struct wifi_session *session, int live, double now) {
    size_t total = 0;
    int n;

    for (n = 0; n < PIECES; n++) {
        uint64_t before = l->position, end = 0;
        size_t got = iq_ring_read_on(ring, &l->position, l->raw,
                                     SAMPLE_BLOCK_PAIRS,
                                     profile->bytes_per_pair, &end);

        if (!got)
            break;
        if (l->started && l->position != before)
            note_jump(l, session, before, end, now);
        if (live && end - l->position > BEHIND_PAIRS) {
            if (l->started)
                wifi_session_skipped(session, end - l->position);
            l->position = end;
            if (!l->started)
                set_clock(l, end, now);
            l->started = 1;
            break;
        }
        if (!l->started)
            set_clock(l, end, now);
        l->started = 1;
        got = sdr_dsp_convert_iq(profile, l->raw,
                                 got * profile->bytes_per_pair, l->i, l->q,
                                 l->magnitude, got);
        wifi_session_feed(session, l->i, l->q, got, l->position,
                          l->anchor_seconds +
                              (double)(l->position - l->anchor) /
                                  WIFI_RATE_HZ);
        l->position += got;
        total += got;
    }
    return total;
}
