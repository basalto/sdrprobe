#include "tech/wifi_stream.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "tech/wifi_dsss.h"
#include "tech/wifi_frame.h"

/* Everything is cut on this, which the 16 of one preamble and the 20 of the
   other both divide. */
#define GRID 320
/* The longest frame there is, at 1 Mb/s, and a piece after it. */
#define ROOM (700000 + 2 * 131072)
#define CHUNKS (ROOM / WIFI_CHUNK_PAIRS)
#define CODES (ROOM / WIFI_CODE_PAIRS)
#define CODE_CHUNKS (WIFI_CODE_PAIRS / WIFI_CHUNK_PAIRS)
/* What is kept behind the place looked at: a frame is noticed somewhere in its
   preamble, and 802.11b's lasts 2880 samples. */
#define BEHIND (12 * GRID)

#define CELL_PAIRS 160
#define CELLS (WIFI_USE_PAIRS / CELL_PAIRS)
/* A cell is in use when it is this much over the quiet level: 4 dB, where the
   mean of 160 samples of noise moves by a third of one. */
#define CELL_BUSY 2.5f
/* The quiet level is the lowest of a second's: a channel can be full for a
   tenth of one. */
#define FLOORS 10

struct wifi_stream {
    float i[ROOM], q[ROOM];
    struct wifi_ofdm_chunk chunks[CHUNKS];
    uint64_t base;           /* the position of i[0], on the grid */
    size_t count;            /* samples held */
    size_t chunk_count;
    struct wifi_code codes[CODES];
    size_t code_count;
    size_t at;               /* the chunk looked at next */
    size_t code_at;          /* and the code */
    size_t need;             /* samples wanted before looking at it again */
    int no_b;                /* 802.11b is not looked for */
    int joined;              /* there are samples to follow on from */

    /* How the channel is used. Two stretches, as a frame can run on. */
    float cell[2 * CELLS];
    unsigned char covered[2 * CELLS];
    uint64_t cells_at;       /* the position of cell[0], or UINT64_MAX */
    uint64_t cells_to;       /* and where the next one begins */
    float floors[FLOORS];
    int floor_count;

    struct wifi_funnel funnel;
    struct wifi_phy_frame frame;
};

struct wifi_stream *wifi_stream_make(void) {
    struct wifi_stream *s = calloc(1, sizeof(*s));

    if (s)
        s->cells_at = UINT64_MAX;
    return s;
}

void wifi_stream_free(struct wifi_stream *s) {
    free(s);
}

void wifi_stream_look_for_b(struct wifi_stream *s, int on) {
    s->no_b = !on;
}

void wifi_stream_reset(struct wifi_stream *s) {
    s->count = s->chunk_count = s->code_count = 0;
    s->at = s->code_at = s->need = 0;
    s->joined = 0;
    s->cells_at = UINT64_MAX;
    s->floor_count = 0;
}

const struct wifi_funnel *wifi_stream_funnel(const struct wifi_stream *s) {
    return &s->funnel;
}

/* ---- How the channel is used ---- */

static int float_order(const void *a, const void *b) {
    float x = *(const float *)a, y = *(const float *)b;

    return (x > y) - (x < y);
}

/* The energy of what just came. */
static void fill_cells(struct wifi_stream *s) {
    uint64_t end = s->base + s->count;

    if (s->cells_at == UINT64_MAX) {
        /* From the next whole stretch on. */
        s->cells_at = (s->base + WIFI_USE_PAIRS - 1) / WIFI_USE_PAIRS *
                      WIFI_USE_PAIRS;
        s->cells_to = s->cells_at;
        memset(s->covered, 0, sizeof(s->covered));
    }
    while (s->cells_to + CELL_PAIRS <= end &&
           s->cells_to < s->cells_at + 2 * (uint64_t)WIFI_USE_PAIRS) {
        size_t chunk = (size_t)(s->cells_to - s->base) / WIFI_CHUNK_PAIRS;
        float sum = 0;
        int n;

        if (chunk + CELL_PAIRS / WIFI_CHUNK_PAIRS > s->chunk_count)
            break;
        for (n = 0; n < CELL_PAIRS / WIFI_CHUNK_PAIRS; n++)
            sum += s->chunks[chunk + (size_t)n].energy;
        s->cell[(s->cells_to - s->cells_at) / CELL_PAIRS] = sum / CELL_PAIRS;
        s->cells_to += CELL_PAIRS;
    }
}

static void cover(struct wifi_stream *s, uint64_t from, uint64_t pairs) {
    uint64_t at;

    if (s->cells_at == UINT64_MAX)
        return;
    for (at = from / CELL_PAIRS * CELL_PAIRS; at < from + pairs;
         at += CELL_PAIRS)
        if (at >= s->cells_at &&
            at < s->cells_at + 2 * (uint64_t)WIFI_USE_PAIRS)
            s->covered[(at - s->cells_at) / CELL_PAIRS] = 1;
}

/* Everything before this has been looked at both ways. */
static size_t looked_to(const struct wifi_stream *s) {
    size_t a = s->at * WIFI_CHUNK_PAIRS, b = s->code_at * WIFI_CODE_PAIRS;

    return a < b ? a : b;
}

/* Say how a stretch was used once everything in it has been looked at. */
static void close_stretches(struct wifi_stream *s,
                            const struct wifi_listener *to) {
    static float sorted[CELLS];
    uint64_t done = s->base + looked_to(s);

    while (s->cells_at != UINT64_MAX &&
           done >= s->cells_at + WIFI_USE_PAIRS &&
           s->cells_to >= s->cells_at + WIFI_USE_PAIRS) {
        struct wifi_use use = { .at = s->cells_at };
        float floor;
        int n, other = 0;

        memcpy(sorted, s->cell, sizeof(sorted));
        qsort(sorted, CELLS, sizeof(*sorted), float_order);
        memmove(s->floors + 1, s->floors, (FLOORS - 1) * sizeof(*s->floors));
        s->floors[0] = sorted[CELLS / 10];
        if (s->floor_count < FLOORS)
            s->floor_count++;
        floor = s->floors[0];
        for (n = 1; n < s->floor_count; n++)
            floor = fminf(floor, s->floors[n]);
        for (n = 0; n < CELLS; n++)
            other += !s->covered[n] && s->cell[n] > CELL_BUSY * floor;
        use.other = (float)other / CELLS;
        if (to->use)
            to->use(to->context, &use);
        memmove(s->cell, s->cell + CELLS, CELLS * sizeof(*s->cell));
        memmove(s->covered, s->covered + CELLS, CELLS);
        memset(s->covered + CELLS, 0, CELLS);
        s->cells_at += WIFI_USE_PAIRS;
        fill_cells(s);
    }
}

/* ---- Frames ---- */

static void say(struct wifi_stream *s, const struct wifi_phy_frame *f,
                int read, const struct wifi_listener *to) {
    struct wifi_heard heard = {
        .at = s->base + f->start, .pairs = (uint32_t)(f->end - f->start),
        .format = f->format, .rate_kbps = f->rate_kbps, .length = f->length,
        .width_mhz = f->width_mhz, .offset_hz = f->offset_hz,
        .power = f->power, .snr_db = f->snr_db, .read = read,
        .octets = read ? f->octets : NULL, .trace = &f->trace
    };

    cover(s, heard.at, heard.pairs);
    to->frame(to->context, &heard);
}

/* What a frame carried is not kept past the call that was given it. */
static void forget(struct wifi_phy_frame *f) {
    memset(f->octets, 0, sizeof(f->octets));
}

static int check_passes(const struct wifi_phy_frame *f) {
    const uint8_t *tail = f->octets + f->length - WIFI_CHECK_OCTETS;

    return f->length > WIFI_CHECK_OCTETS &&
           wifi_check_sequence(f->octets,
                               (size_t)f->length - WIFI_CHECK_OCTETS) ==
               ((uint32_t)tail[0] | (uint32_t)tail[1] << 8 |
                (uint32_t)tail[2] << 16 | (uint32_t)tail[3] << 24);
}

static size_t chunk_after(size_t pair) {
    return (pair + WIFI_CHUNK_PAIRS - 1) / WIFI_CHUNK_PAIRS;
}

/* Go on from here, both ways. */
static void go_on(struct wifi_stream *s, size_t pair) {
    s->at = chunk_after(pair);
    s->code_at = (pair + WIFI_CODE_PAIRS - 1) / WIFI_CODE_PAIRS;
}

/* Look at what opens next, 802.11b or the other. Returns 0 when more samples
   are wanted. */
static int look(struct wifi_stream *s, int coded,
                const struct wifi_listener *to) {
    struct wifi_phy_frame *f = &s->frame;
    size_t from = coded ? s->code_at * WIFI_CODE_PAIRS +
                              (size_t)s->codes[s->code_at].phase
                        : s->at * WIFI_CHUNK_PAIRS;
    enum wifi_phy_result result;
    int read;

    s->funnel.opened += s->need == 0;
    result = coded ? wifi_dsss_read(s->i, s->q, s->count, from, f)
                   : wifi_ofdm_read(s->i, s->q, s->count, from, f);
    if (result == WIFI_PHY_MORE) {
        s->need = f->need;
        return 0;
    }
    s->need = 0;
    if (result == WIFI_PHY_NOTHING) {
        if (coded)
            s->code_at = f->end / WIFI_CODE_PAIRS + 1;
        else
            s->at += 2;
        return 1;
    }
    s->funnel.preambles++;
    if (result == WIFI_PHY_BAD_SIGNAL) {
        go_on(s, coded ? f->end : f->start + 320);
        return 1;
    }
    s->funnel.signals++;
    if (result == WIFI_PHY_UNREAD) {
        s->funnel.unread++;
        say(s, f, 0, to);
        go_on(s, f->end);
        return 1;
    }
    read = check_passes(f);
    s->funnel.read += read;
    s->funnel.failed += !read;
    say(s, f, read, to);
    forget(f);
    /* A stronger frame may have begun on top of one that failed. */
    go_on(s, read ? f->end : f->start + (coded ? 192 * 20 : 400));
    return 1;
}

static void scan(struct wifi_stream *s, const struct wifi_listener *to) {
    for (;;) {
        /* In the order of the stream, or what is found would depend on how
           much of it there was. */
        int coded = s->code_at * CODE_CHUNKS < s->at, skip;

        if (coded ? s->code_at >= s->code_count
                  : s->at + WIFI_OFDM_OPENING > s->chunk_count)
            return;
        if (s->need > s->count)
            return;
        if (!s->need && coded && !wifi_dsss_opens(s->codes + s->code_at)) {
            s->code_at++;
            continue;
        }
        if (!s->need && !coded && !wifi_ofdm_opens(s->chunks + s->at, &skip)) {
            s->at += (size_t)skip;
            continue;
        }
        if (!look(s, coded, to))
            return;
    }
}

/* Let go of what has been settled. */
static void shed(struct wifi_stream *s) {
    size_t done = looked_to(s), held;

    if (s->cells_at != UINT64_MAX && s->cells_to < s->base + done)
        done = s->cells_to > s->base ? (size_t)(s->cells_to - s->base) : 0;
    if (done > s->count)
        done = s->count;
    done = done > BEHIND ? (done - BEHIND) / GRID * GRID : 0;
    if (!done || (done < ROOM / 4 && s->count - done > done))
        return;              /* more to move than there is to gain */
    held = s->count - done;
    memmove(s->i, s->i + done, held * sizeof(*s->i));
    memmove(s->q, s->q + done, held * sizeof(*s->q));
    s->chunk_count -= done / WIFI_CHUNK_PAIRS;
    memmove(s->chunks, s->chunks + done / WIFI_CHUNK_PAIRS,
            s->chunk_count * sizeof(*s->chunks));
    s->code_count -= done / WIFI_CODE_PAIRS;
    memmove(s->codes, s->codes + done / WIFI_CODE_PAIRS,
            s->code_count * sizeof(*s->codes));
    s->at -= done / WIFI_CHUNK_PAIRS;
    s->code_at -= done / WIFI_CODE_PAIRS;
    s->need = s->need > done ? s->need - done : 0;
    s->base += done;
    s->count = held;
}

static size_t smaller(size_t a, size_t b) {
    return a < b ? a : b;
}

void wifi_stream_feed(struct wifi_stream *s, const float *i, const float *q,
                      size_t count, uint64_t first,
                      const struct wifi_listener *to) {
    if (!s->joined) {
        /* The grid is the stream's own, whatever the first piece begins at. */
        size_t spare = (size_t)((GRID - first % GRID) % GRID);

        if (spare >= count)
            return;
        i += spare;
        q += spare;
        count -= spare;
        s->base = first + spare;
        s->joined = 1;
    }
    while (count) {
        size_t take = smaller(count, ROOM - s->count), whole;

        memcpy(s->i + s->count, i, take * sizeof(*i));
        memcpy(s->q + s->count, q, take * sizeof(*q));
        s->count += take;
        i += take;
        q += take;
        count -= take;
        whole = s->count >= WIFI_CHUNK_PAIRS
                    ? s->count / WIFI_CHUNK_PAIRS - 1 : 0;
        if (whole > s->chunk_count) {
            size_t from = s->chunk_count * WIFI_CHUNK_PAIRS;

            wifi_ofdm_chunks(s->i + from, s->q + from, whole - s->chunk_count,
                             s->chunks + s->chunk_count);
            s->chunk_count = whole;
        }
        whole = s->count >= WIFI_CODE_SPAN
                    ? (s->count - WIFI_CODE_SPAN) / WIFI_CODE_PAIRS + 1 : 0;
        if (whole > s->code_count) {
            size_t from = s->code_count * WIFI_CODE_PAIRS;

            /* Codes of nothing open nothing, and are passed over. */
            if (s->no_b)
                memset(s->codes + s->code_count, 0,
                       (whole - s->code_count) * sizeof(*s->codes));
            else
                wifi_dsss_codes(s->i + from, s->q + from,
                                whole - s->code_count,
                                s->codes + s->code_count);
            s->code_count = whole;
        }
        fill_cells(s);
        scan(s, to);
        close_stretches(s, to);
        shed(s);
    }
}
