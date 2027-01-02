#include "tech/wifi_frame.h"

#include <stdio.h>
#include <string.h>

const char *wifi_kind_name(enum wifi_kind kind) {
    switch (kind) {
    case WIFI_KIND_BEACON: return "beacon";
    case WIFI_KIND_PROBE_RESPONSE: return "probe response";
    case WIFI_KIND_PROBE_REQUEST: return "probe request";
    case WIFI_KIND_MANAGEMENT: return "management";
    case WIFI_KIND_ACK: return "ack";
    case WIFI_KIND_CTS: return "cts";
    case WIFI_KIND_RTS: return "rts";
    case WIFI_KIND_CONTROL: return "control";
    case WIFI_KIND_DATA: return "data";
    case WIFI_KIND_COUNT: break;
    }
    return "unknown";
}

const char *wifi_security_name(enum wifi_security security) {
    switch (security) {
    case WIFI_SECURITY_OPEN: return "open";
    case WIFI_SECURITY_OWE: return "OWE";
    case WIFI_SECURITY_WEP: return "WEP";
    case WIFI_SECURITY_WPA: return "WPA";
    case WIFI_SECURITY_WPA2: return "WPA2";
    case WIFI_SECURITY_WPA2_WPA3: return "WPA2/WPA3";
    case WIFI_SECURITY_WPA3: return "WPA3";
    case WIFI_SECURITY_ENTERPRISE: return "enterprise";
    case WIFI_SECURITY_UNKNOWN: break;
    }
    return "unknown";
}

uint32_t wifi_check_sequence(const uint8_t *octets, size_t length) {
    static uint32_t table[256];
    uint32_t reg = 0xffffffffu;
    size_t n;

    if (!table[1]) {
        uint32_t k;
        int bit;

        for (k = 0; k < 256; k++) {
            uint32_t v = k;

            for (bit = 0; bit < 8; bit++)
                v = v & 1 ? v >> 1 ^ 0xedb88320u : v >> 1;
            table[k] = v;
        }
    }
    for (n = 0; n < length; n++)
        reg = reg >> 8 ^ table[(reg ^ octets[n]) & 0xff];
    return ~reg;
}

static unsigned two(const uint8_t *at) {
    return at[0] | (unsigned)at[1] << 8;
}

/* ---- Elements ---- */

/* A suite is an organisation's three octets and a number; `wpa` is the older
   organisation. Returns 0 for anybody else's. */
static int suite(const uint8_t *at, int wpa) {
    static const uint8_t ieee[3] = { 0x00, 0x0f, 0xac };
    static const uint8_t microsoft[3] = { 0x00, 0x50, 0xf2 };

    return memcmp(at, wpa ? microsoft : ieee, 3) ? 0 : at[3];
}

/* The key managements offered, one bit each (table 9-151), out of an RSN or a
   WPA element. A list cut short gives what it had. */
static uint32_t managements(const uint8_t *at, int length, int wpa) {
    uint32_t offered = 0;
    int skip = 6, count;

    if (length < skip + 2)
        return 0;
    skip += 2 + 4 * (int)two(at + skip);
    if (length < skip + 2)
        return 0;
    for (count = (int)two(at + skip), skip += 2; count > 0 && skip + 4 <= length;
         count--, skip += 4) {
        int number = suite(at + skip, wpa);

        if (number && number < 32)
            offered |= 1u << number;
    }
    return offered;
}

#define BIT(n) (1u << (n))

static enum wifi_security security_of(int private, int has_rsn, uint32_t rsn,
                                      int has_wpa) {
    const uint32_t psk = BIT(2) | BIT(4) | BIT(6) | BIT(19) | BIT(20);
    const uint32_t sae = BIT(8) | BIT(9) | BIT(24) | BIT(25);
    const uint32_t office = BIT(1) | BIT(3) | BIT(5) | BIT(11) | BIT(12) |
                            BIT(13) | BIT(22) | BIT(23);

    if (has_rsn) {
        if (rsn & sae)
            return rsn & psk ? WIFI_SECURITY_WPA2_WPA3 : WIFI_SECURITY_WPA3;
        if (rsn & psk)
            return WIFI_SECURITY_WPA2;
        if (rsn & office)
            return WIFI_SECURITY_ENTERPRISE;
        if (rsn & BIT(18))
            return WIFI_SECURITY_OWE;
        return WIFI_SECURITY_UNKNOWN;
    }
    if (has_wpa)
        return WIFI_SECURITY_WPA;
    return private ? WIFI_SECURITY_WEP : WIFI_SECURITY_OPEN;
}

static void take_rates(const uint8_t *at, int length, struct wifi_network *out) {
    int n;

    for (n = 0; n < length; n++) {
        int kbps = (at[n] & 0x7f) * 500;

        /* Above 54 Mb/s it is a demand and not a rate. */
        if (!kbps || kbps > 54000)
            continue;
        if (!out->slowest_kbps || kbps < out->slowest_kbps)
            out->slowest_kbps = kbps;
        if (kbps > out->fastest_kbps)
            out->fastest_kbps = kbps;
    }
}

static void read_network(const uint8_t *body, int length,
                         struct wifi_network *out) {
    int at = 12, has_rsn = 0, has_wpa = 0, named = 0, from_ht = 0;
    uint32_t rsn = 0;
    int k;

    memset(out, 0, sizeof(*out));
    out->width_mhz = 20;
    out->stations = out->load_percent = -1;
    out->interval = (int)two(body + 8);
    while (at + 2 <= length && at + 2 + body[at + 1] <= length) {
        int id = body[at], size = body[at + 1];
        const uint8_t *v = body + at + 2;

        at += 2 + size;
        switch (id) {
        case 0:
            if (named || size > WIFI_NAME_MAX)
                break;
            named = 1;
            memcpy(out->name, v, (size_t)size);
            out->name_length = size;
            for (k = 0; k < size && !v[k]; k++)
                ;
            out->hidden = k == size;
            if (out->hidden)
                out->name_length = 0;
            break;
        case 1:
        case 50:
            take_rates(v, size, out);
            break;
        case 3:
            if (size >= 1)
                out->channel = v[0];
            break;
        case 7:
            if (size >= 2 && v[0] >= 'A' && v[0] <= 'Z' && v[1] >= 'A' &&
                v[1] <= 'Z')
                memcpy(out->country, v, 2);
            break;
        case 11:
            if (size >= 3) {
                out->stations = (int)two(v);
                out->load_percent = (v[2] * 100 + 127) / 255;
            }
            break;
        case 48:
            has_rsn = 1;
            rsn |= managements(v, size, 0);
            break;
        case 61:             /* 802.11n's operation */
            if (size >= 2) {
                from_ht = v[0];
                if (v[1] & 4 && out->width_mhz < 40)
                    out->width_mhz = 40;
            }
            break;
        case 192:            /* 802.11ac's: 1 is 80, or 160 if it says where */
            if (size >= 3 && v[0] == 1)
                out->width_mhz = v[2] ? 160 : 80;
            else if (size >= 1 && v[0] > 1 && v[0] < 4)
                out->width_mhz = 160;
            break;
        case 221:
            if (size >= 4 && suite(v, 1) == 1)
                has_wpa = 1;
            break;
        }
    }
    if (!out->channel)
        out->channel = from_ht;
    out->security = security_of(two(body + 10) >> 4 & 1, has_rsn, rsn, has_wpa);
}

static void read_asked(const uint8_t *body, int length, struct wifi_frame *out) {
    int at = 0;

    while (at + 2 <= length && at + 2 + body[at + 1] <= length) {
        if (body[at] == 0) {
            if (body[at + 1] && body[at + 1] <= WIFI_NAME_MAX) {
                out->asks_name = 1;
                out->asked_length = body[at + 1];
                memcpy(out->asked, body + at + 2, body[at + 1]);
            }
            return;
        }
        at += 2 + body[at + 1];
    }
}

/* ---- The header ---- */

static enum wifi_kind kind_of(int type, int subtype) {
    if (type == 0)
        return subtype == 8 ? WIFI_KIND_BEACON
               : subtype == 5 ? WIFI_KIND_PROBE_RESPONSE
               : subtype == 4 ? WIFI_KIND_PROBE_REQUEST : WIFI_KIND_MANAGEMENT;
    if (type == 1)
        return subtype == 13 ? WIFI_KIND_ACK
               : subtype == 12 ? WIFI_KIND_CTS
               : subtype == 11 ? WIFI_KIND_RTS : WIFI_KIND_CONTROL;
    return WIFI_KIND_DATA;
}

/* How many addresses a control frame has. Those that are not in the standard's
   list are taken to have the one that every frame does. */
static int control_addresses(int subtype) {
    switch (subtype) {
    case 2:                  /* trigger */
    case 4:                  /* beamforming report poll */
    case 5:                  /* a sounding's announcement */
    case 8:                  /* block ack request */
    case 9:                  /* block ack */
    case 10:                 /* power-save poll */
    case 11:                 /* rts */
    case 14:                 /* end of a contention-free period */
    case 15:
        return 2;
    }
    return 1;
}

/* Who is who in a frame between stations and an access point, by the two bits
   that say which way it goes (table 9-30). */
static void data_parties(struct wifi_frame *out, int to_ap, int from_ap) {
    out->to = 0;
    out->from = 1;
    out->network = to_ap && from_ap ? -1 : to_ap ? 0 : from_ap ? 1 : 2;
}

int wifi_frame_read(const uint8_t *octets, int length, struct wifi_frame *out) {
    const uint8_t *tail;
    int end = length - WIFI_CHECK_OCTETS, size, n, to_ap, from_ap, ordered;
    int body = 0;            /* fixed fields a described network has */

    memset(out, 0, sizeof(*out));
    out->to = out->from = out->network = -1;
    out->sequence = out->fragment = out->priority = out->duration_us = -1;
    if (end < 10)
        return -1;
    tail = octets + end;
    if (wifi_check_sequence(octets, (size_t)end) !=
        ((uint32_t)two(tail) | (uint32_t)two(tail + 2) << 16))
        return -1;
    if (octets[0] & 3)
        return -1;           /* a version nobody has defined */
    out->type = octets[0] >> 2 & 3;
    out->subtype = octets[0] >> 4;
    out->kind = kind_of(out->type, out->subtype);
    to_ap = octets[1] & 1;
    from_ap = octets[1] >> 1 & 1;
    out->retry = octets[1] >> 3 & 1;
    out->protected_contents = octets[1] >> 6 & 1;
    ordered = octets[1] >> 7;
    if (out->type == 3)
        return -1;           /* not sent in this band */
    if (!(octets[3] & 0x80))
        out->duration_us = (int)two(octets + 2);
    if (out->type == 1) {
        out->address_count = control_addresses(out->subtype);
        size = 4 + WIFI_ADDRESS_OCTETS * out->address_count;
        out->to = 0;
        out->from = out->address_count > 1 ? 1 : -1;
    } else {
        int four = out->type == 2 && to_ap && from_ap;
        int qos = out->type == 2 && out->subtype & 8;

        out->address_count = four ? 4 : 3;
        size = 24 + (four ? 6 : 0) + (qos ? 2 : 0);
        if (ordered && (qos || out->type == 0))
            size += 4;
        if (size > end)
            return -1;
        out->sequence = (int)(two(octets + 22) >> 4);
        out->fragment = octets[22] & 15;
        if (qos)
            out->priority = octets[four ? 30 : 24] & 15;
        if (out->type == 2) {
            data_parties(out, to_ap, from_ap);
        } else {
            out->to = 0;
            out->from = 1;
            out->network = 2;
        }
    }
    if (size > end)
        return -1;
    out->header_length = size;
    for (n = 0; n < out->address_count; n++)
        memcpy(out->address[n], octets + (n < 3 ? 4 + 6 * n : 24),
               WIFI_ADDRESS_OCTETS);
    if (out->kind == WIFI_KIND_BEACON || out->kind == WIFI_KIND_PROBE_RESPONSE)
        body = 12;
    if (body && end - size >= body) {
        read_network(octets + size, end - size, &out->details);
        out->has_details = 1;
    }
    if (out->kind == WIFI_KIND_PROBE_REQUEST)
        read_asked(octets + size, end - size, out);
    return 0;
}

int wifi_frame_kept(const struct wifi_frame *frame, int length) {
    switch (frame->kind) {
    case WIFI_KIND_BEACON:
    case WIFI_KIND_PROBE_RESPONSE:
    case WIFI_KIND_PROBE_REQUEST:
        return length - WIFI_CHECK_OCTETS;
    default:
        return frame->header_length;
    }
}

/* ---- Text ---- */

void wifi_address_text(const uint8_t *a, char out[18]) {
    snprintf(out, 18, "%02x:%02x:%02x:%02x:%02x:%02x", a[0], a[1], a[2], a[3],
             a[4], a[5]);
}

/* How many octets the printable UTF-8 character at `at` takes, or 0 when it is
   not one: cut short, longer than it need be, a surrogate, past the end of the
   code, or a control. */
static int character(const uint8_t *at, int left) {
    uint32_t code;
    int size, n;

    if (at[0] < 0x80)
        return at[0] >= 0x20 && at[0] != 0x7f;
    size = (at[0] & 0xe0) == 0xc0 ? 2 : (at[0] & 0xf0) == 0xe0 ? 3
           : (at[0] & 0xf8) == 0xf0 ? 4 : 0;
    if (!size || size > left)
        return 0;
    code = at[0] & (0x7fu >> size);
    for (n = 1; n < size; n++) {
        if ((at[n] & 0xc0) != 0x80)
            return 0;
        code = code << 6 | (at[n] & 0x3f);
    }
    if (code < (size == 2 ? 0xa0u : size == 3 ? 0x800u : 0x10000u) ||
        code > 0x10ffff || (code >= 0xd800 && code < 0xe000))
        return 0;
    /* What turns text round or hides in it: a name could pass for another. */
    if ((code >= 0x200b && code <= 0x200f) ||
        (code >= 0x2028 && code <= 0x202e) ||
        (code >= 0x2060 && code <= 0x206f) || code == 0xfeff)
        return 0;
    return size;
}

void wifi_name_text(const uint8_t *name, int length, char *out, size_t cap) {
    size_t at = 0;
    int n = 0;

    if (!cap)
        return;
    while (n < length) {
        int size = character(name + n, length - n);
        int plain = size && !(name[n] == '\\' && n + 1 < length &&
                              name[n + 1] == 'x');

        if (at + (plain ? (size_t)size : 4) >= cap)
            break;
        if (plain) {
            memcpy(out + at, name + n, (size_t)size);
            at += (size_t)size;
            n += size;
        } else {
            snprintf(out + at, cap - at, "\\x%02x", name[n++]);
            at += 4;
        }
    }
    out[at] = '\0';
}
