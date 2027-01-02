#ifndef WIFI_OFDM_H
#define WIFI_OFDM_H

#include <stddef.h>
#include <stdint.h>

#include "tech/wifi_phy.h"

/*
 * 802.11a/g: one frame from samples to octets, at 20 MS/s and nothing else
 * (802.11-2020 clause 17).
 *
 * A frame opens with ten repeats of 16 samples, then a known symbol sent
 * twice, then a signal field with the rate and the length, then the data in
 * symbols of 80 samples. **The signal field has one parity bit, so half of
 * all noise passes it**: what is believed is the 32-bit check sequence at the
 * end of the octets, which is wifi_frame.h's.
 *
 * Newer formats open the same way, with a signal field that says 6 Mb/s and
 * covers the whole frame. They are told apart by the symbols after it and
 * named only when the check that format carries passes.
 */

#define WIFI_SYMBOL_PAIRS 80

/* The quiet-air half: one of these for every 16 samples. */
#define WIFI_CHUNK_PAIRS 16
struct wifi_ofdm_chunk {
    float re, im;            /* against the 16 samples after it */
    float half;              /* |.|, against the samples 8 later */
    float energy;
};

/* `count` chunks from `i`, `q`, which need 16 samples more than that. */
void wifi_ofdm_chunks(const float *i, const float *q, size_t count,
                      struct wifi_ofdm_chunk *out);

/* How many chunks wifi_ofdm_opens() looks at. */
#define WIFI_OFDM_OPENING 16
/*
 * Whether a frame may open at or just after this chunk. Returns 1 when it may
 * and 0 when not. `skip` is how many chunks are settled either way: a carrier
 * that stays, such as a Bluetooth burst, repeats every 16 samples too, and is
 * passed over whole.
 */
int wifi_ofdm_opens(const struct wifi_ofdm_chunk *chunks, int *skip);

/*
 * Read the frame that opens near `from`, out of `count` samples. `from` is
 * where wifi_ofdm_opens() said.
 */
enum wifi_phy_result wifi_ofdm_read(const float *i, const float *q,
                                     size_t count, size_t from,
                                     struct wifi_phy_frame *out);

/* The rates, slowest first, and the bits a data symbol of each carries. */
#define WIFI_OFDM_RATES 8
int wifi_ofdm_rate_kbps(int index);

/* The eight-bit check in 802.11n's and ac's own signal fields, over `count`
   bits (802.11-2020, 19.3.9.4.4). */
unsigned wifi_signal_crc8(const uint8_t *bits, int count);

#endif
