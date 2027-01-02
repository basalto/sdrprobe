#ifndef WIFI_CHANNEL_H
#define WIFI_CHANNEL_H

/*
 * WiFi's channels. At 2.4 GHz, 1 to 13, five megahertz apart where a network
 * takes twenty; 14 is Japan's and is not here. At 5 GHz, 36 to 64 and 100 to
 * 140 by fours, which do not overlap. A wide network spans several and sends
 * its beacons on one, its primary channel.
 */
enum wifi_band {
    WIFI_BAND_24 = 2,
    WIFI_BAND_5 = 5
};

#define WIFI_CHANNELS_MAX 32

/* How many there are in both, and the `index`th of them. */
static inline int wifi_channel_count(void) {
    return WIFI_CHANNELS_MAX;
}
static inline int wifi_channel_at(int index) {
    if (index < 0 || index >= WIFI_CHANNELS_MAX)
        return 0;
    return index < 13 ? index + 1
                      : index < 21 ? 36 + 4 * (index - 13)
                                   : 100 + 4 * (index - 21);
}

static inline int wifi_channel_known(int channel) {
    return channel >= 1 &&
           (channel <= 13 ||
            (channel % 4 == 0 && ((channel >= 36 && channel <= 64) ||
                                  (channel >= 100 && channel <= 140))));
}

/* Of a channel there is. */
static inline enum wifi_band wifi_channel_band(int channel) {
    return channel <= 14 ? WIFI_BAND_24 : WIFI_BAND_5;
}
static inline const char *wifi_band_name(enum wifi_band band) {
    return band == WIFI_BAND_5 ? "5 GHz" : "2.4 GHz";
}

/* The channel that is listened to before any is chosen: at 2.4 GHz one of the
   three that do not overlap. */
static inline int wifi_band_opens_on(enum wifi_band band) {
    return band == WIFI_BAND_5 ? 36 : 6;
}

/* The middle of a channel, or 0 when it is not one of these. */
static inline double wifi_channel_hz(int channel) {
    if (!wifi_channel_known(channel))
        return 0.0;
    return (wifi_channel_band(channel) == WIFI_BAND_5 ? 5000e6 : 2407e6) +
           5e6 * channel;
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
