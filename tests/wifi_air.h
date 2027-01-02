#ifndef WIFI_AIR_H
#define WIFI_AIR_H

#include <stdlib.h>
#include <string.h>

#include "tech/wifi_session.h"
#include "wifi_frames.h"
#include "wifi_tx.h"

/* Invented frames through the whole chain into a session, one after another
   with a little quiet between them. */
struct wifi_air {
    struct wifi_session *session;
    uint64_t at;             /* in the stream, at 20 MS/s */
    double level;
    uint32_t seed;
};

static inline struct wifi_air wifi_air_make(int channel) {
    struct wifi_air a = { wifi_session_make(), 40000, 1.0, 5 };

    wifi_session_tuned(a.session, channel, 1.0f);
    return a;
}

/* `tx` is freed, and may be none, which is quiet. */
static inline void wifi_air_put(struct wifi_air *a, struct wifi_tx *tx,
                                size_t after) {
    struct wifi_tx_path path = { .snr_db = 200, .offset_hz = 12e3 };
    size_t pairs = tx ? wifi_tx_pairs(tx) : 0, all = pairs + after, n;
    float *i = calloc(all, sizeof(*i)), *q = calloc(all, sizeof(*q));

    if (tx)
        wifi_tx_send(tx, &path, i + 400, q + 400, pairs + 40, 20);
    free(tx);
    for (n = 0; n < all; n++) {
        i[n] = (float)(a->level * i[n] + 0.0005 * wifi_tx_normal(&a->seed));
        q[n] = (float)(a->level * q[n] + 0.0005 * wifi_tx_normal(&a->seed));
    }
    wifi_session_feed(a->session, i, q, all, a->at, (double)a->at / 20e6);
    a->at += all;
    free(i);
    free(q);
}

static inline void wifi_air_quiet(struct wifi_air *a, size_t pairs) {
    wifi_air_put(a, NULL, pairs);
}

/* At 24 Mb/s. */
static inline void wifi_air_send(struct wifi_air *a, struct wifi_octets f) {
    wifi_air_put(a, wifi_tx_frame(4, f.at, f.length, 33), 2000);
}

#endif
