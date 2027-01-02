#ifndef WIFI_CHANNEL_H
#define WIFI_CHANNEL_H

/*
 * WiFi's channels at 2.4 GHz: 1 to 13, five megahertz apart, where a network
 * takes twenty. 14 is Japan's and is not here.
 */

#define WIFI_CHANNELS_MAX 13

/* How many there are, and the `index`th of them. */
static inline int wifi_channel_count(void) {
    return 13;
}
static inline int wifi_channel_at(int index) {
    return index >= 0 && index < wifi_channel_count() ? index + 1 : 0;
}

/* The middle of a channel, or 0 when it is not one of these. */
static inline double wifi_channel_hz(int channel) {
    return channel >= 1 && channel <= 13 ? 2407e6 + 5e6 * channel : 0.0;
}

/* The channel a receiver at `hz` is on, or 0 when it is on none. */
static inline int wifi_channel_of(double hz) {
    int n;

    for (n = 0; n < wifi_channel_count(); n++) {
        double off = wifi_channel_hz(wifi_channel_at(n)) - hz;

        if (off < 1e6 && off > -1e6)
            return wifi_channel_at(n);
    }
    return 0;
}

#endif
