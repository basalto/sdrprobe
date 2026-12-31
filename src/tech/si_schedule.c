#include "tech/si_schedule.h"

void lte_si_windows(const struct si_schedule *s, int message,
                    uint8_t out[LTE_SI_SUBFRAMES]) {
    int from = (message - 1) * s->window, n;

    for (n = from; n < from + s->window; n++)
        if (n % 20 != 5)
            out[n % LTE_SI_SUBFRAMES] = 1;
}

#define LATER "added in a release this does not know"

const char *lte_si_holds(int type, char letter) {
    static const char *const holds[] = {
        [1] = "operators, area, cell identity, band, this list",
        [2] = "access limits, shared channel settings, timers, uplink "
              "frequency, 5G flag",
        [3] = "when to change cell: levels, timers, priority",
        [4] = "neighbours on this frequency, and cells to avoid",
        [5] = "other LTE frequencies: width, priority, levels, neighbours",
        [6] = "3G frequencies: priority and levels",
        [7] = "GSM channels: priority and levels",
        [8] = "CDMA2000 frequencies and neighbours",
        [9] = "the name of a home cell",
        [10] = "earthquake and tsunami warning, first notice",
        [11] = "earthquake and tsunami warning, text",
        [12] = "public warning messages",
        [13] = "multimedia broadcast: where its control is",
        [14] = "access limits for devices that can wait",
        [15] = "multimedia broadcast: service areas",
        [16] = "GPS time and UTC",
        [17] = "Wi-Fi networks to move traffic to",
        [18] = "direct links between handsets: communication",
        [19] = "direct links between handsets: discovery",
        [20] = "multimedia broadcast to one cell: its control",
        [21] = "links between vehicles",
        [24] = "5G frequencies: band, block timing, priority, levels",
        [25] = "access limits by category, for the 5G core",
        [26] = "links between vehicles, additions",
        [27] = "NB-IoT frequencies",
        [28] = "links between vehicles over 5G",
        [29] = "resources reserved beside narrowband devices",
        [30] = "disaster roaming",
        [31] = "satellite position and timing",
        [32] = "when satellites cover this place",
        [33] = "neighbouring satellites",
    };

    if (letter)
        return type == 26 ? "5G bands usable together with this cell" : LATER;
    if (type < 0 || type >= (int)(sizeof(holds) / sizeof(holds[0])) ||
        !holds[type])
        return LATER;
    return holds[type];
}

const char *nr_si_holds(int type) {
    static const char *const holds[] = {
        [1] = "operators, area, cell identity, band, this list",
        [2] = "when to change cell: levels, timers, priority",
        [3] = "neighbours on this frequency, and cells to avoid",
        [4] = "other 5G frequencies: block timing, priority, levels",
        [5] = "LTE frequencies: width, priority, levels, neighbours",
        [6] = "earthquake and tsunami warning, first notice",
        [7] = "earthquake and tsunami warning, text",
        [8] = "public warning messages",
        [9] = "GPS time and UTC",
        [10] = "names of private networks",
        [11] = "what to measure while idle",
        [12] = "direct links between handsets",
        [13] = "links between vehicles over LTE",
        [14] = "links between vehicles over LTE, additions",
    };

    if (type < 0 || type >= (int)(sizeof(holds) / sizeof(holds[0])) ||
        !holds[type])
        return LATER;
    return holds[type];
}
