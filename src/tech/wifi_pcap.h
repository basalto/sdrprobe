#ifndef WIFI_PCAP_H
#define WIFI_PCAP_H

#include <stddef.h>
#include <stdint.h>

#include "tech/wifi_session.h"

/*
 * A frame of the log as a pcap record, for other programs to read: a radiotap
 * header (time, rate, channel, level) and the octets that were kept, with the
 * length it had on the air in the record. Its check is left out.
 *
 * The level is in decibels over WIFI_PCAP_LEVEL_DBFS, in the radiotap field
 * that is for a reference of one's own: nothing here knows dBm.
 */
#define WIFI_PCAP_FILE_OCTETS 24
#define WIFI_PCAP_TAP_OCTETS 23
#define WIFI_PCAP_RECORD_MAX (16 + WIFI_PCAP_TAP_OCTETS + WIFI_KEPT_MAX)
#define WIFI_PCAP_LEVEL_DBFS (-128.0f)

/* What a file begins with. */
size_t wifi_pcap_begin(uint8_t out[WIFI_PCAP_FILE_OCTETS]);

/* One frame, `wall` seconds since 1970 at the moment it came. Returns its
   length, or 0 for a frame of which nothing was read. */
size_t wifi_pcap_record(const struct wifi_log_entry *entry, double wall,
                        uint8_t out[WIFI_PCAP_RECORD_MAX]);

#endif
