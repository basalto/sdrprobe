#ifndef WIFI_LISTEN_H
#define WIFI_LISTEN_H

#include <stddef.h>
#include <stdint.h>

#include "core/device_profile.h"
#include "core/iq_ring.h"
#include "tech/wifi_session.h"

/*
 * The samples of one channel from the ring to the session, in order and each
 * once.
 *
 * They come from the ring and not from the block slot, which drops a block
 * whenever this thread is busy. A receiver does not wait either, so when this
 * falls too far behind it goes to the newest and says how much it passed by:
 * time nobody listened to is not quiet air.
 */
struct wifi_listen;

/* Further behind than this, and it goes to the newest. */
#define WIFI_BEHIND_SECONDS 0.25

struct wifi_listen *wifi_listen_make(void);
void wifi_listen_free(struct wifi_listen *l);

/* What is in the ring from here on is another tuning's, or begins anew. */
void wifi_listen_restart(struct wifi_listen *l);

/*
 * Hear what there is, about 50 ms at most, and return how many pairs that was.
 * 0 is that the ring has no more yet. `live` is whether samples go on coming
 * whether or not this keeps up; a recording read by a script waits.
 */
size_t wifi_listen_step(struct wifi_listen *l, struct iq_ring *ring,
                        const struct device_profile *profile,
                        struct wifi_session *session, int live, double now);

#endif
