#include "check.h"

#include "model/scope_view_model.h"
#include "model/survey_mark.h"
#include "model/survey_view_model.h"
#include "server/viewer_link.h"
#include "server/websocket.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

/*
 * The Viewer link over real loopback sockets -- no window, no receiver, no
 * hardware, and no reason to fake what a socket does when the thing being
 * checked *is* what happens on a socket. Every client here is a from-scratch
 * WebSocket client written for this file, sharing no code with
 * src/server/websocket.c beyond the RFC both implement, the same principle behind
 * scripts/viewer_client.py's own independence.
 *
 * `struct viewer_link` is close to 12 MB (VIEWER_LINK_MAX_CLIENTS clients,
 * each sized for the largest message this link ever sends) -- never a stack
 * local; a fresh one is reset per test via viewer_link_open()/_close().
 */
static struct viewer_link vlink;

static void publish(enum viewer_stream stream, struct viewer_models models) {
    viewer_link_publish(&vlink, stream, &models);
}

static uint16_t open_test_link(void) {
    struct sockaddr_in addr;
    socklen_t addr_len = sizeof(addr);

    check_true("the vlink opens on an OS-assigned loopback port",
              viewer_link_open(&vlink, 0, INADDR_LOOPBACK, NULL) == 0);
    memset(&addr, 0, sizeof(addr));
    getsockname(vlink.listen_fd, (struct sockaddr *)&addr, &addr_len);
    return ntohs(addr.sin_port);
}

/* ADR-0027's amendment (2026-09-17): still loopback -- a real non-loopback
   bind is not this file's business, since binding is `bind()`'s own
   business and not what changed -- but with a token every request must
   now carry. */
static uint16_t open_test_link_with_token(const char *token) {
    struct sockaddr_in addr;
    socklen_t addr_len = sizeof(addr);

    check_true("the vlink opens on an OS-assigned loopback port, with a "
              "token required",
              viewer_link_open(&vlink, 0, INADDR_LOOPBACK, token) == 0);
    memset(&addr, 0, sizeof(addr));
    getsockname(vlink.listen_fd, (struct sockaddr *)&addr, &addr_len);
    return ntohs(addr.sin_port);
}

/* A from-scratch client: connect, mask outgoing frames (RFC 6455 5.1), parse
   incoming ones (never masked -- a server's own rule this file is not the
   one to enforce, only to rely on). */
struct test_client {
    int fd;
    uint8_t buf[1 << 20];
    size_t have;
    size_t read_pos; /* bytes at the front already handed out by
                        client_next_frame() -- see its own comment */
};

/* Seconds after which a test stops waiting. It is only for giving up: nothing
   here takes longer on a slower machine and then passes. */
#define CLIENT_PATIENCE 10.0

static double seconds_now(void) {
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/*
 * Non-blocking from the moment it connects. This is one process playing
 * both roles -- client and server -- so nothing drives viewer_link_poll()
 * while a blocking call sits waiting for the other side; every read below
 * interleaves with a poll() instead.
 */
/*
 * `rcvbuf`, when nonzero, is set before connect() -- the window a TCP
 * handshake advertises is fixed at that point, so shrinking SO_RCVBUF
 * afterwards does not un-advertise a larger window already given out.
 * Used by the interleaving test below to make its peer's window close
 * quickly and on purpose rather than depending on how many rounds a
 * tight, unpaced loop happens to need to fill the kernel's own buffer --
 * observed to vary between "never in 5000 rounds" and "in one jump,
 * never landing on a partial write" on this machine.
 */
static int client_connect_rcvbuf(struct test_client *tc, uint16_t port,
                                 int rcvbuf) {
    struct sockaddr_in addr;
    int flags;

    tc->fd = socket(AF_INET, SOCK_STREAM, 0);
    tc->have = 0;
    tc->read_pos = 0;
    if (rcvbuf > 0)
        setsockopt(tc->fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));
    setsockopt(tc->fd, IPPROTO_TCP, TCP_NODELAY, &(int){ 1 }, sizeof(int));
    flags = fcntl(tc->fd, F_GETFL, 0);
    fcntl(tc->fd, F_SETFL, flags | O_NONBLOCK);
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);
    connect(tc->fd, (struct sockaddr *)&addr, sizeof(addr)); /* EINPROGRESS ok */
    return 0;
}

static int client_connect(struct test_client *tc, uint16_t port) {
    return client_connect_rcvbuf(tc, port, 0);
}

/* `path` lets a caller test the token gate (ADR-0027's amendment) against
   the upgrade path itself, e.g. "/viewer?token=...". Every one of this
   file's other 19 call sites goes through client_handshake() below,
   unaffected, since a bare "/viewer" is what they all mean. */
static int client_handshake_path(struct test_client *tc, const char *path) {
    char req[512];
    char resp[4096];
    size_t resp_have = 0;
    int len;
    double give_up = seconds_now() + CLIENT_PATIENCE;

    len = snprintf(req, sizeof(req),
                  "GET %s HTTP/1.1\r\nHost: x\r\nUpgrade: websocket\r\n"
                  "Connection: Upgrade\r\n"
                  "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                  "Sec-WebSocket-Version: 13\r\n\r\n",
                  path);
    send(tc->fd, req, (size_t)len, 0);
    while (seconds_now() < give_up) {
        ssize_t n;

        viewer_link_poll(&vlink, 5);
        n = recv(tc->fd, resp + resp_have, sizeof(resp) - 1 - resp_have, 0);
        if (n > 0) {
            resp_have += (size_t)n;
            resp[resp_have] = '\0';
            if (strstr(resp, "\r\n\r\n"))
                return strstr(resp, "101") ? 0 : -1;
        }
    }
    return -1; /* never completed */
}

static int client_handshake(struct test_client *tc) {
    return client_handshake_path(tc, "/viewer");
}

static void client_send_frame(struct test_client *tc, int opcode,
                             const uint8_t *payload, size_t len) {
    uint8_t header[14];
    uint8_t mask[4] = { 0x11, 0x22, 0x33, 0x44 };
    size_t header_len;
    uint8_t masked[512];
    size_t i;

    header[0] = (uint8_t)(0x80 | opcode);
    if (len <= 125) {
        header[1] = (uint8_t)(0x80 | len);
        header_len = 2;
    } else {
        header[1] = 0x80 | 126;
        header[2] = (uint8_t)(len >> 8);
        header[3] = (uint8_t)len;
        header_len = 4;
    }
    memcpy(header + header_len, mask, 4);
    header_len += 4;
    for (i = 0; i < len; i++)
        masked[i] = (uint8_t)(payload[i] ^ mask[i % 4]);
    send(tc->fd, header, header_len, 0);
    if (len > 0)
        send(tc->fd, masked, len, 0);
}

static void client_send_text(struct test_client *tc, const char *text) {
    client_send_frame(tc, WEBSOCKET_OP_TEXT, (const uint8_t *)text,
                     strlen(text));
}

/* The frame at `at` of what the client holds: the offset after it, or 0 when it
   is not whole yet. */
static size_t client_frame_at(const struct test_client *tc, size_t at,
                              int *opcode, size_t *payload, size_t *len) {
    const uint8_t *p = tc->buf + at;
    size_t have = tc->have - at, off = 2, k;

    if (have < 2)
        return 0;
    *opcode = p[0] & 0x0F;
    *len = p[1] & 0x7F;
    if (*len >= 126) {
        off = *len == 126 ? 4 : 10;
        if (have < off)
            return 0;
        for (*len = 0, k = 2; k < off; k++)
            *len = *len << 8 | p[k];
    }
    *payload = at + off;
    return have < off + *len ? 0 : at + off + *len;
}

/* Takes the pong carrying `mark` out of what the client holds. */
static int client_take_pong(struct test_client *tc, const char *mark) {
    size_t at = tc->read_pos, next, payload, len;
    int opcode;

    for (; (next = client_frame_at(tc, at, &opcode, &payload, &len)); at = next)
        if (opcode == WEBSOCKET_OP_PONG && len == strlen(mark) &&
            !memcmp(tc->buf + payload, mark, len)) {
            memmove(tc->buf + at, tc->buf + next, tc->have - next);
            tc->have -= next - at;
            return 1;
        }
    return 0;
}

/* One turn of the server and one read. 0 once the server has hung up. */
static int client_turn(struct test_client *tc) {
    ssize_t n;

    viewer_link_poll(&vlink, 5);
    if (tc->have == sizeof(tc->buf))
        return 1;
    n = recv(tc->fd, tc->buf + tc->have, sizeof(tc->buf) - tc->have, 0);
    if (n > 0)
        tc->have += (size_t)n;
    return n > 0 || (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK));
}

/* Whether the server still has something to send to this client. */
static int client_is_owed(const struct test_client *tc) {
    struct sockaddr_in mine, theirs;
    socklen_t size = sizeof(mine);
    int i, s;

    if (getsockname(tc->fd, (struct sockaddr *)&mine, &size) < 0)
        return 0;
    for (i = 0; i < VIEWER_LINK_MAX_CLIENTS; i++) {
        const struct viewer_client *c = &vlink.clients[i];

        size = sizeof(theirs);
        if (c->state != VIEWER_CLIENT_OPEN ||
            getpeername(c->fd, (struct sockaddr *)&theirs, &size) < 0 ||
            theirs.sin_port != mine.sin_port)
            continue;
        for (s = 0; s < VIEWER_STREAM_COUNT; s++)
            if (c->slot[s].length > c->slot[s].sent)
                return 1;
    }
    return 0;
}

/*
 * Until the server has read all this client sent, and this client holds all the
 * server had for it. What is not there after this was not sent, which no count
 * of turns could say.
 *
 * A ping is what settles it, since one connection keeps its order: the pong
 * comes after everything before it. Twice, because the answer to a command is
 * queued when it is read and goes out after the first pong.
 */
static void client_settle(struct test_client *tc) {
    static int pings;
    double give_up = seconds_now() + CLIENT_PATIENCE;
    int pass, up = 1;

    for (pass = 0; pass < 2 && up; pass++) {
        char mark[32];

        while (up && client_is_owed(tc) && seconds_now() < give_up)
            up = client_turn(tc);
        snprintf(mark, sizeof(mark), "settled %d", ++pings);
        client_send_frame(tc, WEBSOCKET_OP_PING, (const uint8_t *)mark,
                          strlen(mark));
        while (up && !client_take_pong(tc, mark)) {
            if (seconds_now() > give_up) {
                check_msg(0, "the link did not answer in %.0f s\n",
                          CLIENT_PATIENCE);
                return;
            }
            up = client_turn(tc);
        }
    }
}

/* Decodes exactly one frame from the front of the client's buffer, per
   RFC 6455 -- server frames are never masked, which this asserts rather
   than assumes. */
/*
 * Decodes exactly one frame, leaving `*payload` valid until the *next*
 * call -- this one only compacts away whatever the *previous* call
 * returned, deferred rather than done before returning. It used to
 * memmove() the just-returned frame's own bytes out of the buffer before
 * handing `*payload` back, which is safe only when nothing follows it
 * (the common case: publish one message, read it, repeat) and silently
 * wrong the moment more than one frame is already buffered -- the
 * memmove overwrites the very bytes `*payload` points to with whatever
 * comes after them, before the caller ever reads a byte of it. Found by
 * ticket 06's own reliability test, which is the first thing here to
 * drain many buffered frames in one loop and check more than an opcode
 * off each one.
 */
static int client_next_frame(struct test_client *tc, int *opcode,
                            const uint8_t **payload, size_t *len) {
    size_t at, next;

    if (tc->read_pos > 0) {
        memmove(tc->buf, tc->buf + tc->read_pos, tc->have - tc->read_pos);
        tc->have -= tc->read_pos;
        tc->read_pos = 0;
    }
    if (tc->have >= 2)
        check_true("a server frame is never masked",
                   (tc->buf[1] & 0x80) == 0);
    next = client_frame_at(tc, 0, opcode, &at, len);
    if (!next)
        return 0;
    *payload = tc->buf + at;
    tc->read_pos = next;
    return 1;
}

static void client_close_conn(struct test_client *tc) {
    close(tc->fd);
}

/* memmem() is a GNU/BSD extension, not POSIX -- this repo's own portability
   posture (_POSIX_C_SOURCE, nothing wider) says no to it, so a byte-string
   search this small is worth five lines rather than a feature-test macro. */
static int contains(const uint8_t *haystack, size_t haystack_len,
                    const char *needle) {
    size_t needle_len = strlen(needle);
    size_t i;

    if (needle_len == 0 || needle_len > haystack_len)
        return 0;
    for (i = 0; i + needle_len <= haystack_len; i++)
        if (memcmp(haystack + i, needle, needle_len) == 0)
            return 1;
    return 0;
}

/* The offset of `needle` in the payload, or -1. For asserting that two
   things arrive in a known order -- which candidate carries which mark,
   where `contains()` alone would pass with the two swapped. */
static long index_of(const uint8_t *haystack, size_t haystack_len,
                     const char *needle) {
    size_t needle_len = strlen(needle);
    size_t i;

    if (needle_len == 0 || needle_len > haystack_len)
        return -1;
    for (i = 0; i + needle_len <= haystack_len; i++)
        if (memcmp(haystack + i, needle, needle_len) == 0)
            return (long)i;
    return -1;
}

static struct scope_view_model a_view_model(void) {
    static float average[2048], peak[2048];
    struct scope_view_model svm;
    int i;

    memset(&svm, 0, sizeof(svm));
    for (i = 0; i < 2048; i++) {
        average[i] = -50.0f - (float)(i % 10);
        peak[i] = -30.0f - (float)(i % 7);
    }
    svm.spectrum_ready = 1;
    svm.spectrum_bins = 2048;
    svm.spectrum_windows = 4;
    svm.spectrum_average = average;
    svm.spectrum_peak = peak;
    /* The tuning is the embedded receiver model's, which is also what
       `receiver_state` is made from -- see
       `.scratch/layer-boundaries/issues/03-*` item 4. */
    svm.receiver.center_hz = 948400000;
    svm.receiver.signal.picked = svm.receiver.signal.reported = 1;
    svm.receiver.signal.hz = 100020000.0;
    svm.receiver.signal.line_count = SIGNAL_REPORT_LINES;
    for (int n = 0; n < SIGNAL_REPORT_LINES; n++) {
        struct signal_report_line *l = &svm.receiver.signal.lines[n];

        memset(l->label, '"', sizeof(l->label) - 1);
        memset(l->text, '"', sizeof(l->text) - 1);
        l->tone = SIGNAL_REPORT_EVIDENCE;
    }
    memset(svm.receiver.signal.notice, 'n',
           sizeof(svm.receiver.signal.notice) - 1);
    svm.receiver.recording = 1;
    svm.receiver.recording_seconds = 1.25;
    snprintf(svm.receiver.recording_path,
             sizeof(svm.receiver.recording_path), "captures/a\"b.bin");
    /* Two sentences of any length, beside everything else at its longest. */
    memset(svm.receiver.failure, '"', sizeof(svm.receiver.failure) - 1);
    memset(svm.receiver.source, '"', sizeof(svm.receiver.source) - 1);
    memcpy(svm.receiver.source, "capture: a.bin", 14);
    svm.receiver.sample_rate_hz = 2000000;
    svm.receiver.ppm = 3;
    svm.receiver.tuning_generation = 1;
    svm.receiver.full_scale = 127.5f;
    svm.receiver.fft_size = 2048;
    svm.receiver.waterfall_floor_dbfs = -114.0f;
    svm.receiver.waterfall_top_dbfs = 6.0f;
    snprintf(svm.receiver.screen, sizeof(svm.receiver.screen), "scope");
    snprintf(svm.receiver.version, sizeof(svm.receiver.version), "v9.9.9");
    return svm;
}

/*
 * Ticket 07's Survey tab: a small swept range, a few candidates, and a
 * status/sweeping pair distinct enough from each other and from the
 * defaults that a wire test cannot pass by accident.
 */
static struct survey_view_model a_survey_view_model(void) {
    static float power[8];
    struct survey_view_model svm;
    int i;

    memset(&svm, 0, sizeof(svm));
    for (i = 0; i < 8; i++)
        power[i] = -60.0f - (float)i;
    svm.sweeping = 1;
    snprintf(svm.status, sizeof(svm.status),
            "Sweeping 88.000 - 108.000 MHz in 13 steps");
    svm.lower_hz = 5150000000.0;
    svm.upper_hz = 5350000000.0;
    svm.bins = 8;
    memcpy(svm.power, power, sizeof(power));
    svm.candidate_count = 1;
    svm.candidates[0].hz = 103400000.0;
    svm.candidates[0].power_dbfs = -12.5f;
    svm.candidates[0].has_carrier = 1;
    svm.candidates[0].width_hz = 150000.0;
    svm.candidates[0].shape = SURVEY_SHAPE_MEDIUM;
    svm.candidates[0].seen = SITE_SEEN_STEADY;
    return svm;
}

static void test_survey_spectrum_wire_format(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct survey_view_model svm = a_survey_view_model();
    int opcode;
    const uint8_t *payload;
    size_t len;
    uint32_t generation, bins;
    uint64_t timestamp_ms, lower_hz, upper_hz;
    float first_power;

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe survey_spectrum");
    client_settle(&tc);

    publish(VIEWER_STREAM_SURVEY_SPECTRUM,
            (struct viewer_models){ .survey = &svm, .tuning_generation = 7,
                .now_ms = 999 });
    client_settle(&tc);

    check_true("a survey_spectrum message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("it is a binary frame", opcode, WEBSOCKET_OP_BINARY);
    check_size("its length matches the wider survey header plus 8 bins",
              len, 36 + 8 * 4);
    check_int("the protocol version is 1", payload[0], 1);
    check_int("the message type is survey_spectrum (3)", payload[1], 3);
    memcpy(&generation, payload + 4, 4);
    check_int("the tuning generation round-trips", (int)generation, 7);
    memcpy(&timestamp_ms, payload + 8, 8);
    check_int("the timestamp round-trips", (int)timestamp_ms, 999);
    memcpy(&bins, payload + 16, 4);
    check_int("bins round-trips", (int)bins, 8);
    memcpy(&lower_hz, payload + 20, 8);
    memcpy(&upper_hz, payload + 28, 8);
    /* Both past 4295 MHz, where 32 bits end. */
    check_true("lower_hz round-trips", lower_hz == 5150000000u);
    check_true("upper_hz round-trips", upper_hz == 5350000000u);
    memcpy(&first_power, payload + 36, 4);
    check_close("the first power bin matches what was published",
               first_power, -60.0, 1e-6);

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

/* A survey nobody has swept has zero bins, and zero bins publishes nothing
   -- not a zero-length payload a client would have to special-case. */
static void test_survey_spectrum_with_no_bins_publishes_nothing(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct survey_view_model svm = a_survey_view_model();
    int opcode;
    const uint8_t *payload;
    size_t len;

    svm.bins = 0;
    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe survey_spectrum");
    client_settle(&tc);

    publish(VIEWER_STREAM_SURVEY_SPECTRUM,
            (struct viewer_models){ .survey = &svm, .tuning_generation = 1,
                .now_ms = 0 });
    client_settle(&tc);

    check_true("nothing arrived",
              !client_next_frame(&tc, &opcode, &payload, &len));

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

static void test_survey_state_wire_format(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct survey_view_model svm = a_survey_view_model();
    struct survey_detail_view detail;
    int opcode;
    const uint8_t *payload;
    size_t len;

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe survey_state");
    client_settle(&tc);

    memset(&detail, 0, sizeof(detail));
    detail.selected = 1;
    snprintf(detail.inspect_label, sizeof(detail.inspect_label),
             "Listen in Decode > FM");
    svm.can_go_back = 1;
    svm.site = "roof \"north\"";
    svm.antenna = "whip";
    svm.site_count = 2;
    svm.sites[0] = svm.site;
    svm.sites[1] = "desk";
    snprintf(svm.site_ppm[0], sizeof(svm.site_ppm[0]), "+32 ppm");
    svm.antenna_count = 1;
    svm.antennas[0] = "whip";
    svm.step = 3;
    svm.step_count = 13;
    svm.change_count = 2;
    svm.missing_count = 1;
    svm.missing[0].hz = 101e6;
    snprintf(svm.missing[0].heard, sizeof(svm.missing[0].heard), "heard once");
    publish(VIEWER_STREAM_SURVEY_STATE,
            (struct viewer_models){ .survey = &svm, .survey_detail = &detail,
                .now_ms = 500 });
    client_settle(&tc);

    check_true("a survey_state message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("it is a text frame", opcode, WEBSOCKET_OP_TEXT);
    check_true("carries its type", contains(payload, len,
              "\"type\":\"survey_state\""));
    check_true("carries sweeping", contains(payload, len,
              "\"sweeping\":true"));
    check_true("carries whether there is a sweep to go back to",
              contains(payload, len, "\"can_go_back\":true"));
    check_true("carries how far the sweep has got",
              contains(payload, len, "\"step\":3,\"step_count\":13,"
              "\"asking\":0,\"ask_count\":0,\"changes\":2,"));
    check_true("carries what has gone quiet",
              contains(payload, len, "],\"missing\":[{\"hz\":101000000,"
              "\"heard\":\"heard once\"}],\"bands\":["));
    check_true("carries what the decoder button reads",
              contains(payload, len,
              "\"inspect_label\":\"Listen in Decode > FM\""));
    check_true("carries the places named before, escaped",
              contains(payload, len, "\"sites\":[\"roof \\\"north\\\"\","
              "\"desk\"],\"site_ppm\":[\"+32 ppm\",\"\"],"
              "\"antennas\":[\"whip\"]"));
    check_true("and the ones in force", contains(payload, len,
              "\"installation\":[\"roof \\\"north\\\"\",\"whip\"]"));
    check_true("carries the status verbatim", contains(payload, len,
              "Sweeping 88.000 - 108.000 MHz in 13 steps"));
    check_true("carries the candidate count", contains(payload, len,
              "\"candidate_count\":1"));
    check_true("carries the candidate's frequency", contains(payload, len,
              "\"hz\":103400000"));
    check_true("carries its shape by name", contains(payload, len,
              "\"shape\":\"medium\""));
    /* No suspicion flags on this candidate, so its mark is a plain signal --
       and it travels by name, not as the enum's integer. */
    check_true("carries its mark by name", contains(payload, len,
              "\"mark\":\"signal\""));

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

/*
 * The pair web-visualization/15 was about: a candidate on the receiver's
 * own comb and one a confirmation pass found empty. The browser had these
 * two swapped for months because the mark crossed as an ordinal and
 * views/survey.js re-declared the enum's order wrong. Sent by name they
 * cannot swap, and this is the check that was missing -- it pins each of the
 * two to its own name, in one message carrying both.
 */
static void test_survey_marks_travel_by_name(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct survey_view_model svm = a_survey_view_model();
    int opcode;
    const uint8_t *payload;
    size_t len;

    /* Two candidates: receiver-like by frequency, and empty by a confirmation
       pass. SURVEY_MARK_FLAG_RECEIVER (0x1) and SURVEY_MARK_FLAG_EMPTY (0x8),
       from survey_mark.h. */
    svm.candidate_count = 2;
    svm.candidates[0].hz = 100000000.0;
    svm.candidates[0].power_dbfs = -20.0f;
    svm.candidates[0].has_carrier = 0;
    svm.candidates[0].flags = SURVEY_MARK_FLAG_RECEIVER;
    /* Through the same precedence `survey_view_model_build()` applies, not
       by naming a mark directly: the point of the candidate carrying its
       mark is that one function decides it, so a fixture that set the field
       by hand would stop exercising that function. */
    svm.candidates[0].mark = survey_mark_of(svm.candidates[0].flags);
    svm.candidates[1].hz = 101000000.0;
    svm.candidates[1].power_dbfs = -30.0f;
    svm.candidates[1].has_carrier = 0;
    svm.candidates[1].flags = SURVEY_MARK_FLAG_EMPTY;
    svm.candidates[1].mark = survey_mark_of(svm.candidates[1].flags);

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe survey_state");
    client_settle(&tc);

    publish(VIEWER_STREAM_SURVEY_STATE,
            (struct viewer_models){ .survey = &svm,
                .survey_detail = &(struct survey_detail_view){0},
                .now_ms = 0 });
    client_settle(&tc);

    check_true("a survey_state message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_true("both marks are on the wire", contains(payload, len,
              "\"mark\":\"receiver\"") && contains(payload, len,
              "\"mark\":\"empty\""));
    /* Tied to the right candidate, not just present: the receiver-like one
       is emitted first (candidate 0), so its mark must appear before the
       empty one's. `contains()` alone passes with the two swapped -- which is
       exactly the bug -- because both strings are still there. */
    check_true("the receiver mark comes before the empty one, as the "
              "candidates were ordered",
              index_of(payload, len, "\"mark\":\"receiver\"") <
              index_of(payload, len, "\"mark\":\"empty\""));
    /* And confirm the two names are what survey_mark.h itself would say, so
       this cannot pass against a name function that has drifted from the enum.
       */
    check_str("receiver is the name of its mark",
             survey_mark_name(SURVEY_MARK_RECEIVER), "receiver");
    check_str("empty is the name of its mark",
             survey_mark_name(SURVEY_MARK_EMPTY), "empty");

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

static void test_survey_streams_are_not_sent_when_unsubscribed(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct survey_view_model svm = a_survey_view_model();
    int opcode;
    const uint8_t *payload;
    size_t len;

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe receiver_state");
    client_settle(&tc);

    publish(VIEWER_STREAM_SURVEY_SPECTRUM,
            (struct viewer_models){ .survey = &svm, .tuning_generation = 1,
                .now_ms = 0 });
    publish(VIEWER_STREAM_SURVEY_STATE,
            (struct viewer_models){ .survey = &svm,
                .survey_detail = &(struct survey_detail_view){0},
                .now_ms = 0 });
    client_settle(&tc);

    check_true("neither new stream reaches a client that did not ask",
              !client_next_frame(&tc, &opcode, &payload, &len));

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

/* Where the receiver is goes to the page that asked, while it asks, and to
   no other. */
static void test_the_position_goes_only_to_who_asks(void) {
    static struct gps_view_model gps;
    const struct gps_position_view position = {
        .known = 1, .latitude = 10.5, .longitude = 20.25 };
    const struct viewer_models models = { .gps = &gps,
                                          .gps_position = &position };
    uint16_t port = open_test_link();
    struct test_client asks, other;
    int opcode, i, asked = 0, others = 0;
    const uint8_t *payload;
    size_t len;

    client_connect(&asks, port);
    client_connect(&other, port);
    client_handshake(&asks);
    client_handshake(&other);
    client_send_text(&asks, "subscribe gps_state gps_position");
    client_send_text(&other, "subscribe gps_state");
    for (i = 0; i < 2; i++) {
        client_settle(&asks);
        client_settle(&other);
        publish(VIEWER_STREAM_GPS_STATE, models);
        publish(VIEWER_STREAM_GPS_POSITION, models);
        client_settle(&asks);
        client_settle(&other);
        while (client_next_frame(&asks, &opcode, &payload, &len))
            asked += contains(payload, len, "10.500000");
        while (client_next_frame(&other, &opcode, &payload, &len)) {
            others++;
            check_true("another page is not sent it",
                       !contains(payload, len, "10.500000"));
        }
        /* Hidden again: the same page stops asking. */
        client_send_text(&asks, "subscribe gps_state");
    }
    check_int("the page that asked had it once, until it hid it", asked, 1);
    check_int("and the other had the rest both times", others, 2);
    client_close_conn(&asks);
    client_close_conn(&other);
    viewer_link_close(&vlink);
}

/*
 * Ticket 14's Phase 4: an FM view model distinct from its defaults in every
 * field a wire test reads, so nothing here can pass on a zeroed struct.
 */
static struct fm_view_model an_fm_view_model(void) {
    struct fm_view_model fvm;
    int i;

    memset(&fvm, 0, sizeof(fvm));
    fvm.pilot_locked = 1;
    fvm.pilot_hz = 19000.16;
    fvm.pilot_ppm = 8.4;
    fvm.pilot_coherence = 0.998;
    fvm.broadcast_stereo = 1;
    fvm.timing_offset = 7;
    fvm.timing_samples_per_symbol = 16;
    fvm.axis_radians = -1.39;
    fvm.pi_valid = 1;
    fvm.pi = 0x8343;
    fvm.pi_repeats = 44;
    fvm.ps_valid = 1;
    snprintf(fvm.ps, sizeof(fvm.ps), "TSF");
    fvm.ps_segments = 4;
    fvm.pty_valid = 1;
    fvm.pty = 1;
    snprintf(fvm.pty_name, sizeof(fvm.pty_name), "news");
    fvm.rt_valid = 1;
    snprintf(fvm.rt, sizeof(fvm.rt), "Cultura em antena2.rtp.pt");
    fvm.bits = 10257;
    fvm.blocks_matched = 162;
    fvm.groups = 44;
    fvm.identified = 44;
    fvm.named = 1;
    snprintf(fvm.reading, sizeof(fvm.reading), "reading the station");
    fvm.reading_tone = FM_READING_GOOD;
    fvm.spectrum_bins = 8;
    fvm.spectrum_bin_hz = 125.0;
    for (i = 0; i < 8; i++)
        fvm.spectrum[i] = -40.0f - (float)i;
    /* A finished band walk, for the Band II table and the waterfall marks:
       the summary the scan decided, and one carrier with a name. */
    fvm.scanning = 0;
    snprintf(fvm.scan_status, sizeof(fvm.scan_status),
             "2 carriers, 1 in stereo, 1 carrying RDS, 1 named.");
    fvm.station_count = 1;
    fvm.stations[0].frequency_hz = 89500000.0;
    fvm.stations[0].power_dbfs = -17.7f;
    fvm.stations[0].stereo = 1;
    fvm.stations[0].rds = 1;
    fvm.stations[0].pi_valid = 1;
    fvm.stations[0].pi = 0x8343;
    snprintf(fvm.stations[0].ps, sizeof(fvm.stations[0].ps), "TSF");
    /* The analysis charts behind "Show charts": a short waveform, a small
       audio spectrum, a handful of symbols, the timing scores and some group
       counts -- enough for each stream to carry something. */
    fvm.audio_points = 4;
    for (i = 0; i < 4; i++)
        fvm.audio_wave[i] = (float)i * 0.1f - 0.15f;
    fvm.audio_spectrum_bins = 4;
    fvm.audio_spectrum_bin_hz = 24.0;
    for (i = 0; i < 4; i++)
        fvm.audio_spectrum[i] = -30.0f - (float)i;
    fvm.scatter_points = 3;
    for (i = 0; i < 3; i++) {
        fvm.scatter_i[i] = (float)i - 1.0f;
        fvm.scatter_q[i] = 0.5f - (float)i;
    }
    for (i = 0; i < FM_RDS_SAMPLES_PER_SYMBOL; i++)
        fvm.timing_energy[i] = (float)i / 16.0f;
    fvm.groups_by_type[0] = 162;
    fvm.groups_by_type[2] = 20;
    return fvm;
}

/*
 * The multiplex rides the same range-carrying header the survey's swept
 * spectrum does, so the two decode identically browser-side. Its range is
 * baseband and is *computed* from the bin count and the bin width rather
 * than carried: 8 bins of 125 Hz is 0 to 1000 Hz.
 */
static void test_fm_spectrum_wire_format(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct fm_view_model fvm = an_fm_view_model();
    int opcode;
    const uint8_t *payload;
    size_t len;
    uint32_t generation, bins;
    uint64_t lower_hz, upper_hz;
    float first_power;

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe fm_spectrum");
    client_settle(&tc);

    publish(VIEWER_STREAM_FM_SPECTRUM,
            (struct viewer_models){ .fm = &fvm, .tuning_generation = 3,
                .now_ms = 777 });
    client_settle(&tc);

    check_true("an fm_spectrum message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("it is a binary frame", opcode, WEBSOCKET_OP_BINARY);
    check_size("its length matches the range header plus 8 bins", len,
              36 + 8 * 4);
    check_int("the protocol version is 1", payload[0], 1);
    check_int("the message type is fm_spectrum (4)", payload[1], 4);
    memcpy(&generation, payload + 4, 4);
    check_int("the tuning generation round-trips", (int)generation, 3);
    memcpy(&bins, payload + 16, 4);
    check_int("bins round-trips", (int)bins, 8);
    memcpy(&lower_hz, payload + 20, 8);
    memcpy(&upper_hz, payload + 28, 8);
    check_int("the multiplex starts at baseband", (int)lower_hz, 0);
    check_int("and runs to bins times the bin width", (int)upper_hz, 1000);
    memcpy(&first_power, payload + 36, 4);
    check_close("the first bin matches what was published", first_power,
               -40.0, 1e-6);

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

/* Nothing has been measured before the first refresh, and that publishes
   nothing -- not a zero-length payload a client would have to special-case,
   the same rule the survey's own empty sweep follows. */
static void test_fm_spectrum_with_no_bins_publishes_nothing(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct fm_view_model fvm = an_fm_view_model();
    int opcode;
    const uint8_t *payload;
    size_t len;

    fvm.spectrum_bins = 0;
    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe fm_spectrum");
    client_settle(&tc);

    publish(VIEWER_STREAM_FM_SPECTRUM,
            (struct viewer_models){ .fm = &fvm, .tuning_generation = 1,
                .now_ms = 0 });
    client_settle(&tc);

    check_true("nothing arrived",
              !client_next_frame(&tc, &opcode, &payload, &len));

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

static void test_fm_state_wire_format(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct fm_view_model fvm = an_fm_view_model();
    int opcode;
    const uint8_t *payload;
    size_t len;

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe fm_state");
    client_settle(&tc);

    publish(VIEWER_STREAM_FM_STATE,
            (struct viewer_models){ .fm = &fvm, .now_ms = 500 });
    client_settle(&tc);

    check_true("an fm_state message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("it is a text frame", opcode, WEBSOCKET_OP_TEXT);
    check_true("carries its type", contains(payload, len,
              "\"type\":\"fm_state\""));
    check_true("carries the pilot's lock", contains(payload, len,
              "\"pilot_locked\":true"));
    check_true("and the pilot's own frequency", contains(payload, len,
              "\"pilot_hz\":19000.16"));
    check_true("carries the identification", contains(payload, len,
              "\"pi\":33603"));
    check_true("carries the name", contains(payload, len, "\"ps\":\"TSF\""));
    check_true("carries the programme type by name", contains(payload, len,
              "\"pty_name\":\"news\""));
    check_true("carries the radio text unwrapped", contains(payload, len,
              "\"rt\":\"Cultura em antena2.rtp.pt\""));
    check_true("carries the funnel's counts", contains(payload, len,
              "\"blocks_matched\":162"));
    /*
     * The two that matter most, and the reason this stream is not just the
     * five counts: the sentence and its emphasis are decided in
     * `fm_view_model.c` and travel already decided, so a browser cannot
     * reach a different verdict about the same counts.
     */
    check_true("carries the funnel's sentence, already decided",
              contains(payload, len,
                       "\"reading\":\"reading the station\""));
    /* By name, never as the enum's integer -- a second reader that
       re-declares the order gets it wrong silently, which is what
       `web-visualization/15` cost. */
    check_true("and how it reads, by name", contains(payload, len,
              "\"reading_tone\":\"good\""));
    /* Band II: the sweep's flag, its summary, and a carrier the browser draws
       as a table row and a waterfall mark. */
    check_true("carries whether a sweep is running", contains(payload, len,
              "\"scanning\":false"));
    check_true("carries the scan's summary", contains(payload, len,
              "\"scan_status\":\"2 carriers, 1 in stereo, 1 carrying RDS, "
              "1 named.\""));
    check_true("carries a found carrier's frequency", contains(payload, len,
              "\"hz\":89500000"));
    check_true("and its name", contains(payload, len, "\"name\":\"TSF\""));
    /* The two small analysis charts ride this state rather than streams of
       their own. */
    check_true("carries the timing scores", contains(payload, len,
              "\"timing_energy\":["));
    check_true("carries the group-type counts", contains(payload, len,
              "\"groups_by_type\":[162,0,20"));

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

/*
 * Whether the staged correction was measured, and what became of the last
 * one: the two facts the page needs to say "saved" or "this run only" without
 * working it out (`web-visualization/18`).
 */
static void test_settings_state_says_what_apply_will_save(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct settings_view_model svm;
    int opcode;
    const uint8_t *payload;
    size_t len;

    memset(&svm, 0, sizeof(svm));
    snprintf(svm.staged_ppm, sizeof(svm.staged_ppm), "32");
    snprintf(svm.staged_ppm_note, sizeof(svm.staged_ppm_note), "measured");
    snprintf(svm.notice, sizeof(svm.notice),
             "+32 PPM saved for this receiver and site");

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe settings_state");
    client_settle(&tc);

    publish(VIEWER_STREAM_SETTINGS_STATE,
            (struct viewer_models){ .settings = &svm, .now_ms = 500 });
    client_settle(&tc);

    check_true("a settings_state message arrived",
               client_next_frame(&tc, &opcode, &payload, &len));
    check_true("the staged PPM says it was measured",
               contains(payload, len,
                        "\"staged\":{\"ppm\":\"32\",\"ppm_note\":\"measured\","));
    check_true("and the last Apply's sentence is whole",
               contains(payload, len,
                        "\"notice\":\"+32 PPM saved for this receiver and "
                        "site\"}"));

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

/* The Calibration page's only sign that staging worked. */
static void test_cal_state_says_what_is_staged(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct calibration_view_model cvm;
    int opcode;
    const uint8_t *payload;
    size_t len;

    memset(&cvm, 0, sizeof(cvm));
    cvm.suggested_ppm = 32;
    cvm.searching = 1;
    cvm.measured_hz = 957569000.0;
    cvm.offset_hz = -31000.0;
    snprintf(cvm.staged_note, sizeof(cvm.staged_note), "+32 PPM staged");
    snprintf(cvm.claim_label, sizeof(cvm.claim_label), "Claim -36 PPM");
    /* More than there is room for, and every sentence at its worst: the
       message must still arrive whole. */
    cvm.passed_count = CALIBRATION_VIEW_PASSED_MAX + 3;
    snprintf(cvm.passed_note, sizeof(cvm.passed_note), "Passed over 9:");
    for (int n = 0; n < CALIBRATION_VIEW_PASSED_MAX; n++)
        memset(cvm.passed[n], '"', sizeof(cvm.passed[n]) - 1);
    snprintf(cvm.passed[0], sizeof(cvm.passed[0]), "ARFCN 17 is not one");
    memset(cvm.status, '"', sizeof(cvm.status) - 1);
    memset(cvm.drift_notice, '"', sizeof(cvm.drift_notice) - 1);

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe cal_state");
    client_settle(&tc);
    publish(VIEWER_STREAM_CAL_STATE,
            (struct viewer_models){ .calibration = &cvm, .now_ms = 500 });
    client_settle(&tc);

    check_true("a cal_state message arrived",
               client_next_frame(&tc, &opcode, &payload, &len));
    check_true("and it carries the search and what it measured",
               contains(payload, len,
                        "\"searching\":true,\"measured_hz\":957569000.0,"
                        "\"offset_hz\":-31000.0,\"have_level\":false"));
    check_true("and it carries the staged sentence",
               contains(payload, len,
                        "\"suggested_ppm\":32,\"applied_ppm\":0,"
                        "\"staged_note\":\"+32 PPM staged\","
                        "\"claim_label\":\"Claim -36 PPM\",\"gsm\""));
    check_true("and what was passed over, under its own line",
               contains(payload, len, "\"passed_note\":\"Passed over 9:\",\"passed\":["
                                      "\"ARFCN 17 is not one\",\"\\\""));
    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

/* The three analysis-chart binary streams behind "Show charts". Each guards on
   its own count, framed like the stream it most resembles: the waveform like a
   waterfall row (one array), the audio spectrum like the multiplex (range
   header), the constellation like a spectrum (two arrays). */
static void test_fm_audio_wire_format(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct fm_view_model fvm = an_fm_view_model();
    int opcode;
    const uint8_t *payload;
    size_t len;
    uint32_t bins;

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe fm_audio");
    client_settle(&tc);

    publish(VIEWER_STREAM_FM_AUDIO,
            (struct viewer_models){ .fm = &fvm, .tuning_generation = 2,
                .now_ms = 99 });
    client_settle(&tc);

    check_true("an fm_audio message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("it is a binary frame", opcode, WEBSOCKET_OP_BINARY);
    check_int("the message type is fm_audio (5)", payload[1], 5);
    memcpy(&bins, payload + 16, 4);
    check_int("the waveform point count round-trips", (int)bins, 4);
    check_size("its length is the base header plus the points", len,
              20 + 4 * 4);

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

static void test_fm_audio_spectrum_wire_format(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct fm_view_model fvm = an_fm_view_model();
    int opcode;
    const uint8_t *payload;
    size_t len;
    uint64_t lower_hz, upper_hz;

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe fm_audio_spectrum");
    client_settle(&tc);

    publish(VIEWER_STREAM_FM_AUDIO_SPECTRUM,
            (struct viewer_models){ .fm = &fvm, .tuning_generation = 2,
                .now_ms = 99 });
    client_settle(&tc);

    check_true("an fm_audio_spectrum message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("it is a binary frame", opcode, WEBSOCKET_OP_BINARY);
    check_int("the message type is fm_audio_spectrum (6)", payload[1], 6);
    memcpy(&lower_hz, payload + 20, 8);
    memcpy(&upper_hz, payload + 28, 8);
    check_int("it starts at baseband", (int)lower_hz, 0);
    check_int("and runs to bins times the bin width", (int)upper_hz, 96);

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

static void test_fm_scatter_wire_format(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct fm_view_model fvm = an_fm_view_model();
    int opcode;
    const uint8_t *payload;
    size_t len;
    uint32_t bins;

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe fm_scatter");
    client_settle(&tc);

    publish(VIEWER_STREAM_FM_SCATTER,
            (struct viewer_models){ .fm = &fvm, .tuning_generation = 2,
                .now_ms = 99 });
    client_settle(&tc);

    check_true("an fm_scatter message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("it is a binary frame", opcode, WEBSOCKET_OP_BINARY);
    check_int("the message type is fm_scatter (7)", payload[1], 7);
    memcpy(&bins, payload + 16, 4);
    check_int("the point count round-trips", (int)bins, 3);
    /* Two arrays, i then q: the header plus 2 * bins floats. */
    check_size("its length carries both arrays", len, 20 + 2 * 3 * 4);

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

/* The Scope's magnitude and scatter: figures ahead of the peaks in one array,
   i then q in two, and a stream wanted only while a page subscribes to it. */
static void test_scope_chart_wire_format(void) {
    static struct scope_charts charts;
    uint16_t port = open_test_link();
    struct test_client tc;
    int opcode;
    const uint8_t *payload;
    size_t len;
    uint32_t bins;
    float value;

    memset(&charts, 0, sizeof(charts));
    charts.magnitude_min = 1.0f;
    charts.magnitude_max = 90.0f;
    charts.duration_ms = 65.536f;
    charts.magnitude_points = 2;
    charts.magnitude[0] = 7.0f;
    charts.scatter_points = 3;
    charts.scatter_q[0] = -0.25f;

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe magnitude");
    client_settle(&tc);
    check_int("a subscribed stream is wanted",
              viewer_link_wanted(&vlink, VIEWER_STREAM_MAGNITUDE), 1);
    check_int("and one nobody shows is not",
              viewer_link_wanted(&vlink, VIEWER_STREAM_SCATTER), 0);

    publish(VIEWER_STREAM_SCATTER,
            (struct viewer_models){ .charts = &charts, .tuning_generation = 2,
                .now_ms = 99 });
    publish(VIEWER_STREAM_MAGNITUDE,
            (struct viewer_models){ .charts = &charts, .tuning_generation = 2,
                .now_ms = 99 });
    client_settle(&tc);
    check_true("a magnitude message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("and it is the only type sent", payload[1], 25);
    memcpy(&bins, payload + 16, 4);
    check_int("it counts the figures with the peaks", (int)bins, 7);
    check_size("one array long", len, 20 + 7 * 4);
    memcpy(&value, payload + 20 + 2 * 4, 4);
    check_close("the third figure is the maximum", value, 90.0, 1e-6);
    memcpy(&value, payload + 20 + 4 * 4, 4);
    check_close("the fifth is the block's length", value, 65.536, 1e-4);
    memcpy(&value, payload + 20 + 5 * 4, 4);
    check_close("and the peaks follow", value, 7.0, 1e-6);

    client_send_text(&tc, "subscribe scatter");
    client_settle(&tc);
    publish(VIEWER_STREAM_SCATTER,
            (struct viewer_models){ .charts = &charts, .tuning_generation = 2,
                .now_ms = 99 });
    client_settle(&tc);
    check_true("a scatter message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("of its own type", payload[1], 26);
    check_size("carrying both arrays", len, 20 + 2 * 3 * 4);
    memcpy(&value, payload + 20 + 3 * 4, 4);
    check_close("i first, then q", value, -0.25, 1e-6);

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

/* The TETRA analysis-chart streams behind "Show charts": the phase-steps
   constellation (two arrays, x then y) and the repeats-within-a-slot profile
   (one array). */
static void test_tetra_chart_wire_format(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct tetra_view_model tvm;
    int opcode;
    const uint8_t *payload;
    size_t len;
    uint32_t bins;
    int i;

    memset(&tvm, 0, sizeof(tvm));
    tvm.scatter_count = 4;
    for (i = 0; i < 4; i++) {
        tvm.scatter_x[i] = (float)i * 0.25f;
        tvm.scatter_y[i] = 1.0f - (float)i * 0.25f;
    }
    tvm.profile_valid = 1;
    tvm.profile_fixed = 180;
    for (i = 0; i < TETRA_SLOT_SYMBOLS; i++)
        tvm.profile[i] = (i % 2) ? 1.0f : 0.0f;

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe tetra_scatter tetra_profile");
    client_settle(&tc);

    publish(VIEWER_STREAM_TETRA_SCATTER,
            (struct viewer_models){ .tetra = &tvm, .tuning_generation = 4,
                .now_ms = 55 });
    publish(VIEWER_STREAM_TETRA_PROFILE,
            (struct viewer_models){ .tetra = &tvm, .tuning_generation = 4,
                .now_ms = 55 });
    client_settle(&tc);

    check_true("a tetra_scatter message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("the message type is tetra_scatter (8)", payload[1], 8);
    memcpy(&bins, payload + 16, 4);
    check_int("the point count round-trips", (int)bins, 4);
    check_size("it carries both arrays", len, 20 + 2 * 4 * 4);

    check_true("a tetra_profile message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("the message type is tetra_profile (9)", payload[1], 9);
    memcpy(&bins, payload + 16, 4);
    check_int("the profile is a full slot", (int)bins, TETRA_SLOT_SYMBOLS);

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

/* The SRD analysis-chart streams behind "Show charts": the demodulated
   envelope and the discretised chips, one array each. */
static void test_srd_chart_wire_format(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct srd_view_model svm;
    int opcode;
    const uint8_t *payload;
    size_t len;
    uint32_t bins;
    int i;

    memset(&svm, 0, sizeof(svm));
    svm.envelope_count = 64;
    for (i = 0; i < 64; i++)
        svm.envelope[i] = (float)i;
    svm.chips_count = 32;
    for (i = 0; i < 32; i++)
        svm.chips[i] = (i % 2) ? 1.0f : 0.0f;

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe srd_envelope srd_chips");
    client_settle(&tc);

    publish(VIEWER_STREAM_SRD_ENVELOPE,
            (struct viewer_models){ .srd = &svm, .tuning_generation = 3,
                .now_ms = 44 });
    publish(VIEWER_STREAM_SRD_CHIPS,
            (struct viewer_models){ .srd = &svm, .tuning_generation = 3,
                .now_ms = 44 });
    client_settle(&tc);

    check_true("an srd_envelope message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("the message type is srd_envelope (10)", payload[1], 10);
    memcpy(&bins, payload + 16, 4);
    check_int("the envelope count round-trips", (int)bins, 64);

    check_true("an srd_chips message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("the message type is srd_chips (11)", payload[1], 11);
    memcpy(&bins, payload + 16, 4);
    check_int("the chip count round-trips", (int)bins, 32);

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

/* The ADS-B analysis-chart streams behind "Show charts": the landscape,
   confidence and envelope (one array each), and the bit-decision scatter (two
   arrays). All guard on the trace being valid. */
static void test_adsb_chart_wire_format(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct adsb_view_model avm;
    int opcode;
    const uint8_t *payload;
    size_t len;
    uint32_t bins;
    int i;

    memset(&avm, 0, sizeof(avm));
    avm.trace_valid = 1;
    avm.trace_bits = 56;
    avm.landscape_count = ADSB_TRACE_LANDSCAPE;
    avm.envelope_count = 48;
    for (i = 0; i < 56; i++) {
        avm.confidence[i] = 0.5f;
        avm.scatter_x[i] = (float)i - 28.0f;
        avm.scatter_y[i] = 0.5f;
    }

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe adsb_landscape adsb_confidence "
                          "adsb_envelope adsb_scatter");
    client_settle(&tc);

    publish(VIEWER_STREAM_ADSB_LANDSCAPE,
            (struct viewer_models){ .adsb = &avm, .tuning_generation = 7,
                .now_ms = 11 });
    publish(VIEWER_STREAM_ADSB_CONFIDENCE,
            (struct viewer_models){ .adsb = &avm, .tuning_generation = 7,
                .now_ms = 11 });
    publish(VIEWER_STREAM_ADSB_ENVELOPE,
            (struct viewer_models){ .adsb = &avm, .tuning_generation = 7,
                .now_ms = 11 });
    publish(VIEWER_STREAM_ADSB_SCATTER,
            (struct viewer_models){ .adsb = &avm, .tuning_generation = 7,
                .now_ms = 11 });
    client_settle(&tc);

    check_true("an adsb_landscape message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("the type is adsb_landscape (12)", payload[1], 12);

    check_true("an adsb_confidence message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("the type is adsb_confidence (13)", payload[1], 13);
    memcpy(&bins, payload + 16, 4);
    check_int("the confidence count is the bit count", (int)bins, 56);

    check_true("an adsb_envelope message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("the type is adsb_envelope (14)", payload[1], 14);

    check_true("an adsb_scatter message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("the type is adsb_scatter (15)", payload[1], 15);
    memcpy(&bins, payload + 16, 4);
    check_size("it carries both arrays", len, 20 + 2 * 56 * 4);

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

/* The GSM analysis-chart streams behind "View: Burst": the correlation, soft
   magnitudes and phase (one array each) and the SCH constellation (two
   arrays). All guard on a valid SCH burst. */
static void test_gsm_chart_wire_format(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct gsm_view_model gvm;
    int opcode;
    const uint8_t *payload;
    size_t len;
    uint32_t bins;
    float value;
    int i;

    memset(&gvm, 0, sizeof(gvm));
    gvm.sch_valid = 1;
    gvm.sch_count = 60;
    gvm.scatter_count = 60;
    for (i = 0; i < 60; i++) {
        gvm.corr[i] = (float)i;
        gvm.soft_mag[i] = 1.0f;
        gvm.phase[i] = (float)i * 0.1f;
        gvm.differential.x[i] = (i % 2) ? 1.0f : -1.0f;
        gvm.derotated.y[i] = 0.5f;
        gvm.derotated.bit[i] = 1;
    }

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe gsm_corr gsm_soft gsm_phase gsm_scatter");
    client_settle(&tc);

    publish(VIEWER_STREAM_GSM_CORR,
            (struct viewer_models){ .gsm = &gvm, .tuning_generation = 2,
                .now_ms = 9 });
    publish(VIEWER_STREAM_GSM_SOFT,
            (struct viewer_models){ .gsm = &gvm, .tuning_generation = 2,
                .now_ms = 9 });
    publish(VIEWER_STREAM_GSM_PHASE,
            (struct viewer_models){ .gsm = &gvm, .tuning_generation = 2,
                .now_ms = 9 });
    publish(VIEWER_STREAM_GSM_SCATTER,
            (struct viewer_models){ .gsm = &gvm, .tuning_generation = 2,
                .now_ms = 9 });
    client_settle(&tc);

    check_true("a gsm_corr message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("the type is gsm_corr (16)", payload[1], 16);
    memcpy(&bins, payload + 16, 4);
    check_int("the SCH count round-trips", (int)bins, 60);

    check_true("a gsm_soft message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("the type is gsm_soft (17)", payload[1], 17);

    check_true("a gsm_phase message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("the type is gsm_phase (18)", payload[1], 18);

    check_true("a gsm_scatter message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("the type is gsm_scatter (19)", payload[1], 19);
    memcpy(&bins, payload + 16, 4);
    check_size("two clouds and their bits", len, 20 + 2 * 3 * 60 * 4);
    memcpy(&value, payload + 20 + (180 + 60) * 4, 4);
    check_close("the derotated cloud is the second run", value, 0.5, 1e-6);
    memcpy(&value, payload + 20 + (180 + 120) * 4, 4);
    check_close("and its bits the third", value, 1.0, 1e-6);

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

/* The switches of the two decode views, as the page is told them. */
static void test_the_decode_switches_travel(void) {
    static struct gsm_view_model gvm;
    static struct adsb_view_model avm;
    uint16_t port = open_test_link();
    struct test_client tc;
    int opcode;
    const uint8_t *payload;
    size_t len;

    gvm.fine_cfo = 1;
    avm.hold = 1;
    snprintf(avm.trace_text, sizeof(avm.trace_text), "Last frame   DF17");
    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe gsm_state");
    client_settle(&tc);
    publish(VIEWER_STREAM_GSM_STATE,
            (struct viewer_models){ .gsm = &gvm, .now_ms = 9 });
    client_settle(&tc);
    check_true("a gsm_state arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_true("naming each refinement",
              contains(payload, len,
                       "\"filter\":false,\"fncfo\":true,\"trellis\":false"));
    client_send_text(&tc, "subscribe adsb_state");
    client_settle(&tc);
    publish(VIEWER_STREAM_ADSB_STATE,
            (struct viewer_models){ .adsb = &avm, .now_seconds = 1.0,
                .now_ms = 9 });
    client_settle(&tc);
    check_true("an adsb_state arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_true("with the hold and the frame it shows",
              contains(payload, len, "\"hold\":true,"
                       "\"trace\":\"Last frame   DF17\",\"trace_ok\":false"));
    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

/* Every cell a scan can list, each as long as it can be, in one message. */
static void test_a_full_list_of_5g_cells_travels(void) {
    static struct nr_view_model nvm;
    uint16_t port = open_test_link();
    struct test_client tc;
    int opcode, i, k, listed = 0;
    const uint8_t *payload;
    size_t len = 0, at;

    nvm.cell_count = NR_SCAN_MAX_FOUND;
    for (i = 0; i < NR_SCAN_MAX_FOUND; i++) {
        struct nr_view_cell *c = &nvm.cell[i];

        c->hz = 3795.36e6;
        c->pci = 1007;
        memset(c->broadcast, 'b', sizeof(c->broadcast) - 1);
        memset(c->operators, 'o', sizeof(c->operators) - 1);
        memset(c->tracking_areas, 't', sizeof(c->tracking_areas) - 1);
        memset(c->cell_identities, 'i', sizeof(c->cell_identities) - 1);
        for (k = 0; k < NR_FACT_COUNT; k++)
            memset(c->fact[k], 'f', sizeof(c->fact[k]) - 1);
    }
    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe nr_state");
    client_settle(&tc);
    publish(VIEWER_STREAM_NR_STATE,
            (struct viewer_models){ .nr = &nvm, .now_ms = 9 });
    client_settle(&tc);
    check_true("an nr_state arrived",
               client_next_frame(&tc, &opcode, &payload, &len));
    for (at = 0; at + 6 <= len; at++)
        listed += !memcmp(payload + at, "\"pci\":", 6);
    check_int("with all of them", listed, NR_SCAN_MAX_FOUND);
    check_true("the lines of the panel named once",
               contains(payload, len, "\"fact_names\":[\"Band the cell"));
    check_true("and whole", len > 2 && !memcmp(payload + len - 2, "]}", 2));
    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

/* And the longest list an LTE scan can hold. */
static void test_a_full_list_of_lte_cells_travels(void) {
    static struct lte_view_model lvm;
    uint16_t port = open_test_link();
    struct test_client tc;
    int opcode, i, listed = 0;
    const uint8_t *payload;
    size_t len = 0, at;

    lvm.found_count = LTE_VIEW_MODEL_FOUND;
    for (i = 0; i < LTE_VIEW_MODEL_FOUND; i++) {
        struct lte_view_found *f = &lvm.found[i];

        f->earfcn = 65535;
        f->frequency_hz = 2690000000u;
        f->pci = 503;
        f->operators_read = 1;
        memset(f->operators, 'o', sizeof(f->operators) - 1);
        memset(f->tracking_area, 't', sizeof(f->tracking_area) - 1);
        memset(f->cell_identity, 'i', sizeof(f->cell_identity) - 1);
    }
    lvm.here_count = LTE_SESSION_CARRIER_CELLS;
    for (i = 0; i < LTE_SESSION_CARRIER_CELLS; i++) {
        lvm.here[i].pci = 500;
        lvm.here[i].picked = 1;
        memset(lvm.here[i].operators, 'o', sizeof(lvm.here[i].operators) - 1);
    }
    lvm.findings.count = LTE_FINDING_LINES;
    for (i = 0; i < LTE_FINDING_LINES; i++)
        memset(lvm.findings.line[i], 'f', sizeof(lvm.findings.line[i]) - 1);
    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe lte_state");
    client_settle(&tc);
    publish(VIEWER_STREAM_LTE_STATE,
            (struct viewer_models){ .lte = &lvm, .now_ms = 9 });
    client_settle(&tc);
    check_true("an lte_state arrived",
               client_next_frame(&tc, &opcode, &payload, &len));
    for (at = 0; at + 9 <= len; at++)
        listed += !memcmp(payload + at, "\"earfcn\":", 9);
    check_int("with all of them, and the tuning's own", listed,
              LTE_VIEW_MODEL_FOUND + 1);
    check_true("and the carrier's cells", contains(payload, len,
               "\"here\":[{\"pci\":500,\"shown\":false,\"picked\":true,"
               "\"operators\":\"oo"));
    check_true("whose they are", contains(payload, len,
               "\"operators_read\":true,\"tracking_area\":\"tt"));
    check_true("and whole", len > 2 && !memcmp(payload + len - 2, "]}", 2));
    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

/* The LTE analysis-chart streams behind "Show charts": the PSS, SSS, channel
   and port coherence (one array each) and the PBCH constellation (two
   arrays). The trace-backed four guard on trace_valid; the ports on their own
   validity. */
static void test_lte_chart_wire_format(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct lte_view_model lvm;
    int opcode;
    const uint8_t *payload;
    size_t len;
    uint32_t bins;
    int i;

    memset(&lvm, 0, sizeof(lvm));
    lvm.trace_valid = 1;
    lvm.profile_count = 193;
    lvm.candidate_count = 168;
    lvm.channel_count = 72;
    lvm.element_count = 240;
    for (i = 0; i < 240; i++) {
        lvm.element_i[i] = (i % 2) ? 1.0f : -1.0f;
        lvm.element_q[i] = 0.0f;
    }
    lvm.port_coherence_valid = 1;
    lvm.port_count = LTE_PORT_COUNT;

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe lte_pss lte_sss lte_channel "
                          "lte_ports lte_scatter");
    client_settle(&tc);

    publish(VIEWER_STREAM_LTE_PSS,
            (struct viewer_models){ .lte = &lvm, .tuning_generation = 5,
                .now_ms = 22 });
    publish(VIEWER_STREAM_LTE_SSS,
            (struct viewer_models){ .lte = &lvm, .tuning_generation = 5,
                .now_ms = 22 });
    publish(VIEWER_STREAM_LTE_CHANNEL,
            (struct viewer_models){ .lte = &lvm, .tuning_generation = 5,
                .now_ms = 22 });
    publish(VIEWER_STREAM_LTE_PORTS,
            (struct viewer_models){ .lte = &lvm, .tuning_generation = 5,
                .now_ms = 22 });
    publish(VIEWER_STREAM_LTE_SCATTER,
            (struct viewer_models){ .lte = &lvm, .tuning_generation = 5,
                .now_ms = 22 });
    client_settle(&tc);

    check_true("an lte_pss message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("the type is lte_pss (20)", payload[1], 20);
    memcpy(&bins, payload + 16, 4);
    check_int("the PSS profile length round-trips", (int)bins, 193);

    check_true("an lte_sss message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("the type is lte_sss (21)", payload[1], 21);
    memcpy(&bins, payload + 16, 4);
    check_int("168 N_ID_1 candidates", (int)bins, 168);

    check_true("an lte_channel message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("the type is lte_channel (22)", payload[1], 22);
    memcpy(&bins, payload + 16, 4);
    check_int("72 subcarriers", (int)bins, 72);

    check_true("an lte_ports message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("the type is lte_ports (23)", payload[1], 23);
    memcpy(&bins, payload + 16, 4);
    check_int("one bar per port", (int)bins, LTE_PORT_COUNT);

    check_true("an lte_scatter message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("the type is lte_scatter (24)", payload[1], 24);
    memcpy(&bins, payload + 16, 4);
    check_size("it carries both arrays", len, 20 + 2 * 240 * 4);

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

static void test_fm_streams_are_not_sent_when_unsubscribed(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct fm_view_model fvm = an_fm_view_model();
    int opcode;
    const uint8_t *payload;
    size_t len;

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe receiver_state");
    client_settle(&tc);

    publish(VIEWER_STREAM_FM_SPECTRUM,
            (struct viewer_models){ .fm = &fvm, .tuning_generation = 1,
                .now_ms = 0 });
    publish(VIEWER_STREAM_FM_STATE,
            (struct viewer_models){ .fm = &fvm, .now_ms = 0 });
    client_settle(&tc);

    check_true("neither FM stream reaches a client that did not ask",
              !client_next_frame(&tc, &opcode, &payload, &len));

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

/*
 * The subscribe parser walks the stream table, rather than one hand-written
 * branch per name. Ticket 07 found that shape two names short
 * -- `survey_spectrum` and `survey_state` were silently ignored -- so this
 * walks *every* name in the table and asserts each one is honoured, which is
 * the check that was missing then and is what a table makes possible.
 */
static void test_every_stream_name_can_be_subscribed_to(void) {
    static const char *const names[] = {
        "spectrum", "waterfall", "receiver_state", "link_health",
        "command_result", "survey_spectrum", "survey_state", "fm_spectrum",
        "fm_state", "fm_audio", "fm_audio_spectrum", "fm_scatter",
        "gsm_state", "gsm_corr", "gsm_soft", "gsm_phase", "gsm_scatter",
        "adsb_state",
        "adsb_landscape", "adsb_confidence", "adsb_envelope", "adsb_scatter",
        "tetra_state", "tetra_scatter", "tetra_profile", "srd_state",
        "srd_envelope", "srd_chips",
        "lte_state", "nr_state",
        "lte_pss", "lte_sss", "lte_channel", "lte_ports", "lte_scatter",
        "nr_pss", "nr_sss", "nr_channel", "nr_index", "nr_scatter",
        "wifi_state", "wifi_log", "wifi_scatter", "wifi_channel",
        "magnitude", "scatter", "fm_sound",
        "settings_state", "cal_state", "gps_state", "gps_position"
    };
    size_t n = sizeof(names) / sizeof(names[0]);
    uint16_t port = open_test_link();
    struct test_client tc;
    struct fm_view_model fvm = an_fm_view_model();
    struct survey_view_model svm = a_survey_view_model();
    char line[256];
    int opcode;
    const uint8_t *payload;
    size_t len;
    size_t i;

    check_size("the table names every stream in the enum", n,
              (size_t)VIEWER_STREAM_COUNT);

    /* Written out again on purpose: the page spells these names, so a row
       renamed or moved has to fail somewhere. */
    for (i = 0; i < n; i++)
        check_str("the link spells it the same way",
                  viewer_stream_info(i)->name, names[i]);

    /* One name at a time, each on its own fresh subscribe line -- a line
       replaces the whole set, so this also confirms each name reaches its
       own slot rather than a neighbour's. */
    client_connect(&tc, port);
    client_handshake(&tc);
    for (i = 0; i < n; i++) {
        int arrived;

        snprintf(line, sizeof(line), "subscribe %s", names[i]);
        client_send_text(&tc, line);
        client_settle(&tc);
        publish(VIEWER_STREAM_FM_STATE,
                (struct viewer_models){ .fm = &fvm, .now_ms = 0 });
        publish(VIEWER_STREAM_SURVEY_STATE,
                (struct viewer_models){ .survey = &svm,
                    .survey_detail = &(struct survey_detail_view){0},
                    .now_ms = 0 });
        client_settle(&tc);
        arrived = client_next_frame(&tc, &opcode, &payload, &len);
        /* Only the two names published above should deliver anything; the
           point is that the *named* stream is the one that does. */
        if (strcmp(names[i], "fm_state") == 0 ||
            strcmp(names[i], "survey_state") == 0)
            check_msg(arrived, "subscribing to %s delivers it\n", names[i]);
        else
            check_msg(!arrived, "subscribing to %s delivers nothing else\n",
                      names[i]);
        while (client_next_frame(&tc, &opcode, &payload, &len))
            ; /* drain, so the next name starts clean */
    }

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

/* Until the server hangs up, which is how a page ends, or `cap` is full. */
static size_t read_to_the_end(struct test_client *tc, char *resp, size_t cap) {
    double give_up = seconds_now() + CLIENT_PATIENCE;
    size_t have = 0;
    ssize_t n = 1;

    while (n != 0 && have < cap - 1 && seconds_now() < give_up) {
        viewer_link_poll(&vlink, 5);
        n = recv(tc->fd, resp + have, cap - 1 - have, 0);
        if (n > 0)
            have += (size_t)n;
    }
    resp[have] = '\0';
    return have;
}

/* The page is larger than a kernel send buffer, so a browser slow to read it
   used to be sent part of a script and then nothing. */
static void test_a_slow_browser_gets_the_whole_page(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    char req[] = "GET / HTTP/1.1\r\nHost: x\r\n\r\n";
    static char resp[1 << 20];
    const char *length, *body;
    size_t have = 0;
    int i, ended = 0;

    client_connect(&tc, port);
    send(tc.fd, req, strlen(req), 0);
    for (i = 0; i < 20; i++)
        viewer_link_poll(&vlink, 1);
    for (i = 0; i < 4000 && !ended; i++) {
        ssize_t n;

        viewer_link_poll(&vlink, 1);
        n = recv(tc.fd, resp + have, 4096, MSG_DONTWAIT);
        if (n > 0)
            have += (size_t)n;
        ended = n == 0;
    }
    length = strstr(resp, "Content-Length: ");
    body = strstr(resp, "\r\n\r\n");
    check_true("it ends", ended && length && body);
    if (length && body)
        check_int("with every byte promised",
                  (long)(resp + have - (body + 4)), atol(length + 16));
    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

static void test_plain_get_serves_the_page(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    char req[] = "GET / HTTP/1.1\r\nHost: x\r\n\r\n";
    char resp[8192];
    size_t have;

    client_connect(&tc, port);
    send(tc.fd, req, strlen(req), 0);
    have = read_to_the_end(&tc, resp, sizeof(resp));
    check_true("a plain GET gets a response", have > 0);
    check_true("the response is 200 OK", strstr(resp, "200 OK") != NULL);
    check_true("the page mentions the Viewer", strstr(resp, "Viewer") != NULL);
    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

static void test_upgrade_and_receiver_state(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct scope_view_model svm = a_view_model();
    int opcode;
    const uint8_t *payload;
    size_t len;

    client_connect(&tc, port);
    check_int("the handshake succeeds", client_handshake(&tc), 0);
    client_send_text(&tc, "subscribe receiver_state");
    client_settle(&tc);

    publish(VIEWER_STREAM_RECEIVER_STATE,
            (struct viewer_models){ .receiver = &svm.receiver,
                .now_ms = 12345 });
    client_settle(&tc);

    check_true("a receiver_state message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("it is a text frame", opcode, WEBSOCKET_OP_TEXT);
    check_true("it names the center frequency",
              contains(payload, len, "948400000"));
    check_true("it names the tuning generation",
              contains(payload, len, "\"tuning_generation\":1"));
    check_true("it carries the build's version for the footer",
              contains(payload, len, "\"version\":\"v9.9.9\""));
    check_true("it names what is playing",
              contains(payload, len, "\"source\":\"capture: a.bin\\\""));
    check_true("and why it stopped",
              contains(payload, len, "\"failure\":\"\\\""));
    check_true("it names the transform size in use",
              contains(payload, len, "\"fft_size\":2048"));
    check_true("and the waterfall's colour range",
              contains(payload, len, "\"waterfall_floor_dbfs\":-114.0,"
                                     "\"waterfall_top_dbfs\":6.0"));
    check_true("the signal picked and what was done with it",
              contains(payload, len, "\"signal\":{\"hz\":100020000,"
                                     "\"report\":[{\"label\":") &&
                  contains(payload, len, "\"tone\":\"evidence\"}]},"
                                         "\"signal_notice\":\"nnn"));
    check_int("and closes, at its longest", payload[len - 1], '}');
    check_msg(contains(payload, len, "\"timestamp_ms\":"),
              "with everything after it\n");
    check_true("and what is being recorded, escaped",
              contains(payload, len, "\"recording\":{\"active\":true,"
                                     "\"seconds\":1.2,\"path\":"
                                     "\"captures/a\\\"b.bin\""));
    check_true("it says whether there is a receiver to tune",
              contains(payload, len, "\"live\":"));

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

/*
 * Ticket 08: what only the server knows about the link -- per-stream
 * sent/dropped counts and the kernel send-queue high-water mark -- read
 * back out of a real subscribed client, against known values driven in
 * through the same publish functions every other test uses. Unlike
 * receiver_state this is per client rather than one shared payload, so
 * the values checked are this one client's own.
 */
static void test_link_health_reports_this_clients_own_counters(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct scope_view_model svm = a_view_model();
    int opcode;
    const uint8_t *payload;
    size_t len;

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe spectrum link_health");
    client_settle(&tc);

    /* One spectrum message sent, one dropped -- queued twice with no
       poll() in between, so the first is replaced-unsent rather than
       reaching the wire (the same freshness rule ticket 05 pins). */
    publish(VIEWER_STREAM_SPECTRUM,
            (struct viewer_models){ .scope = &svm, .tuning_generation = 1,
                .now_ms = 0 });
    publish(VIEWER_STREAM_SPECTRUM,
            (struct viewer_models){ .scope = &svm, .tuning_generation = 1,
                .now_ms = 0 });
    client_settle(&tc);
    check_true("the first spectrum frame arrived",
              client_next_frame(&tc, &opcode, &payload, &len));

    vlink.clients[0].send_queue_high_water = 4096;
    publish(VIEWER_STREAM_LINK_HEALTH,
            (struct viewer_models){ .server_cpu_percent = 42.5,
                .now_ms = 999 });
    client_settle(&tc);

    check_true("a link_health message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("it is a text frame", opcode, WEBSOCKET_OP_TEXT);
    check_true("it names the type", contains(payload, len, "\"type\":\"link_health\""));
    check_true("it reports one spectrum message sent and one dropped",
              contains(payload, len,
                       "\"spectrum\":{\"sent\":1,\"dropped\":1}"));
    check_true("it reports the send-queue high-water mark",
              contains(payload, len, "\"send_queue_high_water\":4096"));
    check_true("it reports the server CPU percentage handed in",
              contains(payload, len, "\"server_cpu_percent\":42.50"));
    /*
     * Every stream in the enum, not the three this used to name. The
     * hand-written form fell two behind twice without anything noticing --
     * ticket 07's survey pair, ticket 14's FM pair -- so this walks
     * `VIEWER_STREAM_COUNT` and asserts each name is present, which is the
     * check that was missing then and is what a table makes possible.
     */
    {
        static const char *const names[] = {
            "spectrum", "waterfall", "receiver_state", "link_health",
            "command_result", "survey_spectrum", "survey_state",
            "fm_spectrum", "fm_state", "fm_audio", "fm_audio_spectrum",
            "fm_scatter", "gsm_state",
            "gsm_corr", "gsm_soft", "gsm_phase", "gsm_scatter",
            "adsb_state",
            "adsb_landscape", "adsb_confidence", "adsb_envelope",
            "adsb_scatter", "tetra_state",
            "tetra_scatter", "tetra_profile",
            "srd_state", "srd_envelope", "srd_chips",
            "lte_state", "nr_state",
        "lte_pss", "lte_sss", "lte_channel", "lte_ports", "lte_scatter",
        "nr_pss", "nr_sss", "nr_channel", "nr_index", "nr_scatter",
        "wifi_state", "wifi_log", "wifi_scatter", "wifi_channel",
        "magnitude", "scatter", "fm_sound",
        "settings_state", "cal_state", "gps_state", "gps_position"
        };
        size_t n = sizeof(names) / sizeof(names[0]);
        size_t k;

        check_size("the enum has as many streams as names", n,
                  (size_t)VIEWER_STREAM_COUNT);
        for (k = 0; k < n; k++) {
            char needle[64];

            snprintf(needle, sizeof(needle), "\"%s\":{\"sent\":", names[k]);
            check_msg(contains(payload, len, needle),
                      "link_health reports %s\n", names[k]);
        }
    }

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

static void test_link_health_is_not_sent_when_unsubscribed(void) {
    uint16_t port = open_test_link();
    struct test_client tc;

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe spectrum"); /* not link_health */
    client_settle(&tc);

    publish(VIEWER_STREAM_LINK_HEALTH,
            (struct viewer_models){ .server_cpu_percent = 10.0,
                .now_ms = 0 });
    client_settle(&tc);

    check_size("nothing arrives for a stream never subscribed to", tc.have, 0);

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

static void test_spectrum_wire_format(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct scope_view_model svm = a_view_model();
    int opcode;
    const uint8_t *payload;
    size_t len;
    uint32_t generation, bins;
    uint64_t timestamp_ms;
    float first_average, first_peak;

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe spectrum");
    client_settle(&tc);

    publish(VIEWER_STREAM_SPECTRUM,
            (struct viewer_models){ .scope = &svm, .tuning_generation = 1,
                .now_ms = 999 });
    client_settle(&tc);

    check_true("a spectrum message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("it is a binary frame", opcode, WEBSOCKET_OP_BINARY);
    check_size("its length matches header + two 2048-bin float arrays", len,
              20 + 2 * 2048 * 4);
    check_int("the protocol version is 1", payload[0], 1);
    check_int("the message type is spectrum (1)", payload[1], 1);
    memcpy(&generation, payload + 4, 4);
    check_int("the tuning generation round-trips", (int)generation, 1);
    memcpy(&timestamp_ms, payload + 8, 8);
    check_int("the timestamp round-trips", (int)timestamp_ms, 999);
    memcpy(&bins, payload + 16, 4);
    check_int("bins round-trips", (int)bins, 2048);
    memcpy(&first_average, payload + 20, 4);
    memcpy(&first_peak, payload + 20 + 2048 * 4, 4);
    check_close("the first average bin matches what was published",
               first_average, -50.0, 1e-6);
    check_close("the first peak bin matches what was published", first_peak,
               -30.0, 1e-6);

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

static void test_waterfall_wire_format(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct scope_view_model svm = a_view_model();
    int opcode;
    const uint8_t *payload;
    size_t len;
    float first_row;

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe waterfall");
    client_settle(&tc);

    publish(VIEWER_STREAM_WATERFALL,
            (struct viewer_models){ .scope = &svm, .tuning_generation = 1,
                .now_ms = 0 });
    client_settle(&tc);

    check_true("a waterfall message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_size("its length matches header + one 2048-bin float array", len,
              20 + 2048 * 4);
    check_int("the message type is waterfall_row (2)", payload[1], 2);
    memcpy(&first_row, payload + 20, 4);
    check_close("the row's first bin matches what was published", first_row,
               -50.0, 1e-6);

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

static void test_unsubscribed_stream_receives_nothing(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct scope_view_model svm = a_view_model();

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe spectrum"); /* not waterfall */
    client_settle(&tc);

    publish(VIEWER_STREAM_WATERFALL,
            (struct viewer_models){ .scope = &svm, .tuning_generation = 1,
                .now_ms = 0 });
    client_settle(&tc);

    check_size("nothing arrives for a stream never subscribed to", tc.have, 0);

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

static void test_resubscribe_replaces_the_whole_set(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct scope_view_model svm = a_view_model();
    int opcode;
    const uint8_t *payload;
    size_t len;

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe spectrum waterfall");
    client_settle(&tc);
    client_send_text(&tc, "subscribe waterfall"); /* drops spectrum */
    client_settle(&tc);

    publish(VIEWER_STREAM_SPECTRUM,
            (struct viewer_models){ .scope = &svm, .tuning_generation = 1,
                .now_ms = 0 });
    publish(VIEWER_STREAM_WATERFALL,
            (struct viewer_models){ .scope = &svm, .tuning_generation = 1,
                .now_ms = 0 });
    client_settle(&tc);

    check_true("the surviving subscription's message arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("it is the waterfall message, not spectrum", payload[1], 2);
    check_true("nothing else follows -- spectrum was dropped by the "
              "resubscribe",
              !client_next_frame(&tc, &opcode, &payload, &len));

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

/* ADR-0027's own rule: at most one unsent message per stream. A client that
   never reads must see the *dropped* count rise on the exact stream it is
   not draining, and never accumulate a queue behind it. */
static void test_a_client_that_never_reads_drops_not_queues(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct scope_view_model svm = a_view_model();
    int i;

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe spectrum");
    client_settle(&tc);

    /* Publish far more than one client-side buffer's worth without this
       test ever reading -- 2048 bins is ~16 KB per message; a couple of
       hundred of those exceeds any socket buffer this vlink would use. */
    for (i = 0; i < 200; i++) {
        svm.receiver.tuning_generation = (uint32_t)i;
        publish(VIEWER_STREAM_SPECTRUM,
                (struct viewer_models){ .scope = &svm,
                    .now_ms = (uint64_t)i });
        viewer_link_poll(&vlink, 0);
    }

    check_true("the stream's dropped count rose",
              vlink.clients[0].slot[VIEWER_STREAM_SPECTRUM].dropped_count > 0);

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

/*
 * Two binary streams over one socket: whichever one only partly reached
 * the wire on an earlier poll() (sent > 0, < length) owns the connection
 * until it finishes. This is the exact condition flush_client() exists
 * for -- before it, viewer_link_poll() flushed every stream with pending
 * data on every call, in a fixed order, whether or not an *earlier*
 * stream still had bytes in flight. Under real backpressure (a slow
 * Viewer's kernel buffer filling while its socket stays writable enough
 * for occasional partial sends) that let a fresh, fully-ready frame reach
 * send() ahead of another frame's leftover bytes -- and since both go
 * out on the *same* socket, "ahead of" means spliced into the middle of
 * it, which corrupts framing no per-message length or checksum can
 * express. Found with a raw-byte diagnostic client that trusts no
 * framing assumptions, unlike this file's own client_next_frame(), which
 * -- like a real Viewer -- believes a length field once it has read one.
 *
 * A genuine partial send needs real kernel backpressure, and how many
 * rounds that takes turned out to depend on this machine's TCP tuning
 * more than on anything worth pinning a check to -- a tight, unpaced
 * loop was observed to either fill the send buffer in one jump (the
 * window closes to exactly 0 and every further send() is refused
 * outright, never partial) or never fill it at all in 5000 rounds. So
 * this drives the exact state a real partial send leaves behind directly
 * -- one stream's slot with 0 < sent < length -- and checks the one
 * thing that state must guarantee: nothing else on this client's socket
 * moves until that stream's own remaining bytes do.
 */
static void test_no_cross_stream_interleaving_under_backpressure(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct scope_view_model svm = a_view_model();
    struct viewer_client *c;
    struct viewer_stream_slot *wf, *sp;
    size_t wf_stalled_at;

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe spectrum waterfall");
    client_settle(&tc);

    c = &vlink.clients[0];
    wf = &c->slot[VIEWER_STREAM_WATERFALL];
    sp = &c->slot[VIEWER_STREAM_SPECTRUM];

    /* A real waterfall frame, actually half-written to the real socket --
       not just accounted as such -- so the client genuinely holds the
       first half of it, exactly as a real partial send() leaves things,
       however many rounds that happens to take on a given machine. */
    publish(VIEWER_STREAM_WATERFALL,
            (struct viewer_models){ .scope = &svm, .tuning_generation = 1,
                .now_ms = 0 });
    check_true("the waterfall frame was queued", wf->length > 0);
    wf_stalled_at = wf->length / 2;
    check_size("the simulated partial send actually reached the socket",
              (size_t)send(c->fd, wf->data, wf_stalled_at, MSG_NOSIGNAL),
              wf_stalled_at);
    wf->sent = wf_stalled_at;
    c->inflight_stream = VIEWER_STREAM_WATERFALL;

    /* A fresh, fully-ready spectrum frame -- exactly what a real block's
       publish leaves queued alongside a stalled stream. */
    publish(VIEWER_STREAM_SPECTRUM,
            (struct viewer_models){ .scope = &svm, .tuning_generation = 1,
                .now_ms = 0 });
    check_true("the spectrum frame was queued", sp->length > 0);
    check_size("spectrum has not been touched yet", sp->sent, 0);

    /* One poll: the socket is genuinely writable here (nothing upstream
       is actually full), so an unguarded per-stream loop would send
       spectrum's whole frame in this same call, ahead of finishing
       waterfall's stalled remainder. */
    viewer_link_poll(&vlink, 5);

    check_size("spectrum was not sent ahead of the in-flight waterfall frame",
              sp->sent, 0);
    check_true("the in-flight waterfall frame made progress instead",
              wf->length == 0 || wf->sent > wf_stalled_at);

    /* Let it fully drain, then confirm spectrum only goes out once
       waterfall's stall is behind it, and both arrive as one clean
       binary frame each -- no third, spliced frame in between. */
    client_settle(&tc);
    {
        int opcode;
        const uint8_t *payload;
        size_t len;

        check_true("a frame arrived", client_next_frame(&tc, &opcode, &payload, &len));
        check_int("...binary", opcode, WEBSOCKET_OP_BINARY);
        check_true("a second frame arrived",
                  client_next_frame(&tc, &opcode, &payload, &len));
        check_int("...binary, too", opcode, WEBSOCKET_OP_BINARY);
        check_true("nothing else follows",
                  !client_next_frame(&tc, &opcode, &payload, &len));
        check_size("nothing undecodable left over", tc.have, 0);
    }

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

static void test_ping_answered_by_pong(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    int opcode;
    const uint8_t *payload;
    size_t len;

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_frame(&tc, WEBSOCKET_OP_PING, (const uint8_t *)"hello", 5);
    client_settle(&tc);

    check_true("a pong arrived", client_next_frame(&tc, &opcode, &payload, &len));
    check_int("opcode is PONG", opcode, WEBSOCKET_OP_PONG);
    check_size("the pong's payload length matches the ping's", len, 5);
    check_true("the pong carries the ping's payload unchanged",
              memcmp(payload, "hello", 5) == 0);

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

static void test_close_handshake(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    uint8_t code[2] = { 0x03, 0xe8 }; /* 1000, normal closure */
    int opcode;
    const uint8_t *payload;
    size_t len;

    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_frame(&tc, WEBSOCKET_OP_CLOSE, code, sizeof(code));
    client_settle(&tc);

    check_true("a close reply arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("opcode is CLOSE", opcode, WEBSOCKET_OP_CLOSE);
    check_true("the client's slot is freed",
              vlink.clients[0].state == VIEWER_CLIENT_CLOSED);

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

static void test_two_clients_are_independent(void) {
    uint16_t port = open_test_link();
    struct test_client spectrum_client, state_client;
    struct scope_view_model svm = a_view_model();
    int opcode;
    const uint8_t *payload;
    size_t len;

    client_connect(&spectrum_client, port);
    client_connect(&state_client, port);
    client_handshake(&spectrum_client);
    client_handshake(&state_client);
    client_send_text(&spectrum_client, "subscribe spectrum");
    client_send_text(&state_client, "subscribe receiver_state");
    client_settle(&spectrum_client);
    client_settle(&state_client);

    publish(VIEWER_STREAM_SPECTRUM,
            (struct viewer_models){ .scope = &svm, .tuning_generation = 1,
                .now_ms = 0 });
    publish(VIEWER_STREAM_RECEIVER_STATE,
            (struct viewer_models){ .receiver = &svm.receiver, .now_ms = 0 });
    client_settle(&spectrum_client);
    client_settle(&state_client);

    check_true("the spectrum client got its message",
              client_next_frame(&spectrum_client, &opcode, &payload, &len));
    check_int("...binary", opcode, WEBSOCKET_OP_BINARY);
    check_true("the spectrum client got nothing else",
              !client_next_frame(&spectrum_client, &opcode, &payload, &len));

    check_true("the receiver_state client got its message",
              client_next_frame(&state_client, &opcode, &payload, &len));
    check_int("...text", opcode, WEBSOCKET_OP_TEXT);
    check_true("the receiver_state client got nothing else",
              !client_next_frame(&state_client, &opcode, &payload, &len));

    client_close_conn(&spectrum_client);
    client_close_conn(&state_client);
    viewer_link_close(&vlink);
}

/*
 * Ticket 06's inbound half: a fake handler in place of retune_receiver(),
 * so what is checked is this module's dispatch (parse, call, report),
 * not the receiver runtime -- which has its own check (check-receiver-runtime).
 */
static int fake_tune_handler(void *ctx, const struct viewer_command *cmd,
                             char *error, size_t error_cap) {
    hertz *last_hz = ctx;

    check_int("the handler only ever sees TUNE", cmd->type, VIEWER_COMMAND_TUNE);
    if (cmd->hz == 0) {
        snprintf(error, error_cap, "refused: 0 Hz is not a real frequency");
        return -1;
    }
    *last_hz = cmd->hz;
    return 0;
}

static int never_called_handler(void *ctx, const struct viewer_command *cmd,
                                char *error, size_t error_cap) {
    int *called = ctx;

    (void)cmd;
    (void)error;
    (void)error_cap;
    *called = 1;
    return 0;
}

static void test_a_valid_tune_command_is_executed_and_reported_ok(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    hertz last_hz = 0;
    int opcode;
    const uint8_t *payload;
    size_t len;

    viewer_link_set_command_handler(&vlink, fake_tune_handler, &last_hz);
    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "tune 948400000");
    client_settle(&tc);

    check_true("a command_result arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_int("it is a text frame", opcode, WEBSOCKET_OP_TEXT);
    check_true("it names the type", contains(payload, len, "\"type\":\"command_result\""));
    check_true("it echoes the command", contains(payload, len, "tune 948400000"));
    check_true("it reports success", contains(payload, len, "\"ok\":true"));
    check_true("its error is null", contains(payload, len, "\"error\":null"));
    check_true("the handler actually ran", last_hz == 948400000u);

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

static void test_a_malformed_command_is_refused_without_calling_the_handler(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    int called = 0;
    int opcode;
    const uint8_t *payload;
    size_t len;

    viewer_link_set_command_handler(&vlink, never_called_handler, &called);
    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "tune abc");
    client_settle(&tc);

    check_true("a command_result arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_true("it reports failure", contains(payload, len, "\"ok\":false"));
    check_true("its error is not null", !contains(payload, len, "\"error\":null"));
    check_int("the handler was never called for a line the parser refused",
             called, 0);

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

static int long_winded_handler(void *ctx, const struct viewer_command *cmd,
                               char *error, size_t error_cap) {
    (void)ctx;
    (void)cmd;
    memset(error, 'r', error_cap - 1);
    error[error_cap - 1] = '\0';
    return -1;
}

/* A result has to arrive whatever was typed and however long the reason is. */
static void test_the_longest_result_is_whole(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    char line[VIEWER_COMMAND_LINE_MAX];
    const uint8_t *payload;
    size_t len = 0;
    int opcode;

    memset(line, 's', sizeof(line) - 1);
    line[sizeof(line) - 1] = '\0';
    memcpy(line, "survey site ", 12);
    viewer_link_set_command_handler(&vlink, long_winded_handler, NULL);
    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, line);
    client_settle(&tc);
    check_true("it arrives", client_next_frame(&tc, &opcode, &payload, &len));
    check_true("with something in it", len > 0);
    check_true("the reason is the handler's", contains(payload, len, "rrrr"));
    check_true("and its end", len > 2 && payload[len - 2] == '"' &&
                                  payload[len - 1] == '}');
    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

static void test_a_command_with_no_handler_set_reports_why(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    int opcode;
    const uint8_t *payload;
    size_t len;

    client_connect(&tc, port); /* no viewer_link_set_command_handler() call */
    client_handshake(&tc);
    client_send_text(&tc, "tune 948400000");
    client_settle(&tc);

    check_true("a command_result arrived",
              client_next_frame(&tc, &opcode, &payload, &len));
    check_true("it reports failure", contains(payload, len, "\"ok\":false"));
    check_true("it says no receiver is attached",
              contains(payload, len, "no receiver attached"));

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

/*
 * Ticket 06's own acceptance criterion, asserted in one run: while
 * spectrum -- a State update -- is genuinely dropping under
 * backpressure, every command sent alongside it still gets exactly one
 * result, in order, none lost. The same never-reads setup as
 * test_a_client_that_never_reads_drops_not_queues, with five commands
 * queued into the same unread socket before the flood, so this also
 * exercises the result FIFO going more than one deep.
 */
static void test_commands_are_never_dropped_while_state_updates_are(void) {
    uint16_t port = open_test_link();
    struct test_client tc;
    struct scope_view_model svm = a_view_model();
    hertz last_hz = 0;
    int i;
    int command_results = 0;
    int ok_count = 0;

    viewer_link_set_command_handler(&vlink, fake_tune_handler, &last_hz);
    client_connect(&tc, port);
    client_handshake(&tc);
    client_send_text(&tc, "subscribe spectrum");
    client_settle(&tc);

    for (i = 0; i < 5; i++) {
        char line[32];

        snprintf(line, sizeof(line), "tune %u", 900000000u + (unsigned)i);
        client_send_text(&tc, line);
    }

    /* Flood spectrum with nothing reading, same as the drops-not-queues
       test -- this also drives the server to read (and dispatch) the
       five queued commands above, since that is the read side of the
       same poll() calls building up the write side's backpressure. */
    for (i = 0; i < 200; i++) {
        svm.receiver.tuning_generation = (uint32_t)i;
        publish(VIEWER_STREAM_SPECTRUM,
                (struct viewer_models){ .scope = &svm,
                    .now_ms = (uint64_t)i });
        viewer_link_poll(&vlink, 0);
    }

    check_true("spectrum genuinely dropped under the same load",
              vlink.clients[0].slot[VIEWER_STREAM_SPECTRUM].dropped_count > 0);

    client_settle(&tc);
    {
        int opcode;
        const uint8_t *payload;
        size_t len;

        while (client_next_frame(&tc, &opcode, &payload, &len)) {
            if (opcode == WEBSOCKET_OP_TEXT &&
                contains(payload, len, "\"type\":\"command_result\"")) {
                command_results++;
                if (contains(payload, len, "\"ok\":true"))
                    ok_count++;
            }
        }
    }

    check_int("all five commands got exactly one result each",
             command_results, 5);
    check_int("all five were executed successfully", ok_count, 5);
    check_true("not one command result was ever dropped",
              vlink.clients[0].slot[VIEWER_STREAM_COMMAND_RESULT].dropped_count == 0);

    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

/* One connect, one raw request, one response read to completion -- the
   shape test_plain_get_serves_the_page() already used, factored out so
   the token-gate tests below are not three copies of the same loop. */
static void raw_get(uint16_t port, const char *path, char *resp,
                    size_t resp_cap) {
    struct test_client tc;
    char req[128];

    snprintf(req, sizeof(req), "GET %s HTTP/1.1\r\nHost: x\r\n\r\n", path);
    client_connect(&tc, port);
    send(tc.fd, req, strlen(req), 0);
    read_to_the_end(&tc, resp, resp_cap);
    client_close_conn(&tc);
}

/*
 * ADR-0027's amendment (2026-09-17): a link opened with a required token
 * refuses every request -- the plain page and the WebSocket upgrade
 * alike -- that does not carry `?token=<exactly this>` in its path,
 * before either branch runs. A link opened with no token (every other
 * test in this file) is unaffected: `token_authorized()` is unconditionally
 * true when there is nothing to check.
 */
static void test_a_required_token_gates_the_plain_page(void) {
    uint16_t port = open_test_link_with_token("secrettoken123");
    char resp[512];

    raw_get(port, "/", resp, sizeof(resp));
    check_true("no token at all is refused", strstr(resp, "401") != NULL);

    raw_get(port, "/?token=wrong", resp, sizeof(resp));
    check_true("a wrong token is refused", strstr(resp, "401") != NULL);

    raw_get(port, "/?token=secrettoken123", resp, sizeof(resp));
    check_true("the correct token is accepted",
              strstr(resp, "200 OK") != NULL);

    /* A token that is a prefix or a superstring of the real one must not
       pass -- pair_len - 6 == token_len in token_authorized() is what
       this pins, since a substring match alone would accept either. */
    raw_get(port, "/?token=secrettoken1234", resp, sizeof(resp));
    check_true("a token one character too long is refused",
              strstr(resp, "401") != NULL);
    raw_get(port, "/?token=secrettoken12", resp, sizeof(resp));
    check_true("a token one character too short is refused",
              strstr(resp, "401") != NULL);

    viewer_link_close(&vlink);
}

static void test_a_required_token_gates_the_upgrade(void) {
    uint16_t port = open_test_link_with_token("secrettoken123");
    struct test_client tc;

    client_connect(&tc, port);
    check_int("an upgrade with no token at all is refused",
             client_handshake(&tc), -1);
    client_close_conn(&tc);

    client_connect(&tc, port);
    check_int("an upgrade with the wrong token is refused",
             client_handshake_path(&tc, "/viewer?token=wrong"), -1);
    client_close_conn(&tc);

    client_connect(&tc, port);
    check_int("an upgrade with the correct token succeeds",
             client_handshake_path(&tc, "/viewer?token=secrettoken123"), 0);
    client_close_conn(&tc);

    viewer_link_close(&vlink);
}

/* A second query parameter either side of `token=` -- the shape a browser
   forwarding location.search alongside something else would produce --
   must not confuse the scan in either direction. */
static void test_the_token_is_found_among_other_query_parameters(void) {
    uint16_t port = open_test_link_with_token("secrettoken123");
    char resp[512];

    raw_get(port, "/?a=1&token=secrettoken123&b=2", resp, sizeof(resp));
    check_true("the token is found with parameters on both sides",
              strstr(resp, "200 OK") != NULL);
    raw_get(port, "/?a=1&token=wrong&b=2", resp, sizeof(resp));
    check_true("and a wrong one there is still refused",
              strstr(resp, "401") != NULL);

    viewer_link_close(&vlink);
}

/*
 * The stream table. Its names have to differ because the subscribe parser
 * takes the first that matches, and its types because a page tells one binary
 * message from another by nothing else.
 */
static void test_the_stream_table(void) {
    int a, b;
    size_t total = 0;

    for (a = 0; a < VIEWER_STREAM_COUNT; a++) {
        const struct viewer_stream_info *info = viewer_stream_info(a);

        check_msg(info->name[0] != '\0' &&
                      strlen(info->name) <= VIEWER_STREAM_NAME_MAX,
                  "stream %d's name fits the stated bound (%s)\n", a,
                  info->name);
        total += strlen(info->name) + 1;
        for (b = 0; b < a; b++) {
            const struct viewer_stream_info *other = viewer_stream_info(b);

            check_msg(strcmp(info->name, other->name) != 0,
                      "stream %d's name is its own (%s)\n", a, info->name);
            check_msg(!info->message_type ||
                          info->message_type != other->message_type,
                      "%s and %s are not one type\n", info->name,
                      other->name);
        }
    }
    check_true("every name together fits the subscription summary",
               total + 1 <= (size_t)VIEWER_SUBSCRIPTION_SUMMARY_MAX);
}

/* One that is too long is counted and said, and what the client was sent
   before and after it is whole. */
static void test_a_message_too_long_is_not_lost_in_silence(void) {
    static struct survey_view_model survey;
    static char name[4000];
    uint16_t port = open_test_link();
    struct survey_detail_view detail = { 0 };
    struct viewer_models models = { .survey = &survey,
                                    .survey_detail = &detail };
    struct test_client tc;
    const uint8_t *payload;
    size_t len;
    int opcode, i;

    memset(name, 'x', sizeof(name) - 1);
    survey.allocation_count = SURVEY_VIEW_MODEL_MAX_BANDS;
    for (i = 0; i < SURVEY_VIEW_MODEL_MAX_BANDS; i++)
        survey.allocations[i].name = name;
    client_connect(&tc, port);
    client_handshake(&tc);

    publish(VIEWER_STREAM_SURVEY_STATE, models);
    check_int("with nobody listening it is not even made",
              (int)vlink.too_long[VIEWER_STREAM_SURVEY_STATE], 0);
    client_send_text(&tc, "subscribe survey_state");
    client_settle(&tc);
    publish(VIEWER_STREAM_SURVEY_STATE, models);
    publish(VIEWER_STREAM_SURVEY_STATE, models);
    client_settle(&tc);
    check_int("each is counted",
              (int)vlink.too_long[VIEWER_STREAM_SURVEY_STATE], 2);
    check_true("and none of it is sent",
               !client_next_frame(&tc, &opcode, &payload, &len));

    survey.allocation_count = 1;
    publish(VIEWER_STREAM_SURVEY_STATE, models);
    client_settle(&tc);
    check_true("the next that fits arrives",
               client_next_frame(&tc, &opcode, &payload, &len) &&
                   payload[len - 1] == '}');
    client_close_conn(&tc);
    viewer_link_close(&vlink);
}

/* Reads every sound frame the client has, checking they run on from `next`. */
static int32_t read_sound(struct test_client *tc, int32_t next, int *messages,
                          uint32_t *generation) {
    int opcode;
    const uint8_t *p;
    size_t len;

    client_settle(tc);
    while (client_next_frame(tc, &opcode, &p, &len)) {
        uint32_t frames, k;
        float rate;

        if (opcode != WEBSOCKET_OP_BINARY || p[1] != 27)
            continue;
        memcpy(generation, p + 4, 4);
        memcpy(&frames, p + 16, 4);
        memcpy(&rate, p + 20, 4);
        check_close("sound says its rate", rate, 50000.0, 0.01);
        check_size("sound is as long as it says", len, 24 + frames * 4);
        for (k = 0; k < frames; k++, next++) {
            int16_t lr[2];

            memcpy(lr, p + 24 + k * 4, 4);
            if (lr[0] != (int16_t)next || lr[1] != (int16_t)-next) {
                check_int("sound arrives in order", lr[0], (int16_t)next);
                return -1;
            }
        }
        (*messages)++;
    }
    return next;
}

static void publish_sound(int32_t first, size_t frames, uint32_t generation) {
    static int16_t block[40000];
    size_t k;

    for (k = 0; k < frames; k++) {
        block[k * 2] = (int16_t)(first + (int32_t)k);
        block[k * 2 + 1] = (int16_t)-(first + (int32_t)k);
    }
    viewer_link_publish_fm_sound(&vlink, block, frames, 50000.0, generation, 1);
}

/*
 * Sound is the one stream that is ordered, so what is pinned is the opposite
 * of the rule every State update follows: nothing replaces an unsent piece.
 */
static void test_sound_is_ordered_and_only_for_listeners(void) {
    uint16_t port = open_test_link();
    struct test_client tc, other;
    int messages = 0, k;
    uint32_t generation = 0;
    int32_t next = 0;

    client_connect(&tc, port);
    client_connect(&other, port);
    client_handshake(&tc);
    client_handshake(&other);
    client_send_text(&tc, "subscribe fm_sound");
    client_send_text(&other, "subscribe fm_state");
    client_settle(&tc);

    /* Ten blocks with nobody reading in between. */
    for (k = 0; k < 10; k++)
        publish_sound(k * 3277, 3277, 4);
    next = read_sound(&tc, next, &messages, &generation);
    check_int("every frame of ten blocks arrives, in order", next, 32770);
    check_int("stamped with its tuning", (int)generation, 4);
    client_settle(&other);
    check_int("nothing is sent to a page that did not ask",
              (int)other.have, 0);
    check_int("and none was counted lost",
              (int)vlink.clients[0].slot[VIEWER_STREAM_FM_SOUND].dropped_count
              + (int)vlink.clients[1].slot[VIEWER_STREAM_FM_SOUND]
                    .dropped_count, 0);

    /* A retune: what was waiting is the station that was left. */
    publish_sound(0, 3277, 4);
    publish_sound(0, 3277, 4);
    publish_sound(100, 3277, 5);
    messages = 0;
    next = read_sound(&tc, 100, &messages, &generation);
    check_int("a retune drops what was waiting", next, 3377);
    check_int("in one message", messages, 1);
    check_int("and only the new tuning is heard", (int)generation, 5);

    /* Stopping: nothing more arrives. */
    publish_sound(0, 3277, 5);
    publish_sound(0, 3277, 5);
    client_send_text(&tc, "subscribe receiver_state");
    client_settle(&tc);
    messages = 0;
    publish_sound(0, 3277, 5);
    read_sound(&tc, 0, &messages, &generation);
    check_int("no sound once it is stopped", messages > 1, 0);

    client_close_conn(&tc);
    client_close_conn(&other);
    viewer_link_close(&vlink);
}

/* A listener that stops reading: its queue ends, and a page that is reading
   gets every State update meanwhile. */
static void test_a_slow_listener_loses_only_its_own_sound(void) {
    uint16_t port = open_test_link();
    struct test_client slow, reader;
    struct viewer_client *c = NULL;
    struct receiver_view_model rvm;
    int k, states = 0;

    client_connect_rcvbuf(&slow, port, 4096);
    client_handshake(&slow);
    client_send_text(&slow, "subscribe fm_sound");
    client_settle(&slow);
    client_connect(&reader, port);
    client_handshake(&reader);
    client_send_text(&reader, "subscribe receiver_state");
    client_settle(&reader);
    for (k = 0; k < VIEWER_LINK_MAX_CLIENTS; k++)
        if (vlink.clients[k].subscribed[VIEWER_STREAM_FM_SOUND])
            c = &vlink.clients[k];
    check_true("the listener is known", c != NULL);

    memset(&rvm, 0, sizeof(rvm));
    for (k = 0; k < 2000 && c; k++) {
        int opcode;
        const uint8_t *p;
        size_t len;

        publish_sound(0, 3277, 1);
        publish(VIEWER_STREAM_RECEIVER_STATE,
                (struct viewer_models){ .receiver = &rvm, .now_ms = 1 });
        client_settle(&reader);
        while (client_next_frame(&reader, &opcode, &p, &len))
            states++;
    }
    check_true("a listener that never reads loses sound", c &&
               c->slot[VIEWER_STREAM_FM_SOUND].dropped_count > 0);
    check_true("its queue stays inside its bound", c &&
               c->sound.count <= VIEWER_SOUND_QUEUE_FRAMES);
    check_int("and the other page misses nothing", states, 2000);

    client_close_conn(&slow);
    client_close_conn(&reader);
    viewer_link_close(&vlink);
}

int main(void) {
    test_sound_is_ordered_and_only_for_listeners();
    test_a_slow_listener_loses_only_its_own_sound();
    test_the_stream_table();
    test_a_message_too_long_is_not_lost_in_silence();
    test_a_slow_browser_gets_the_whole_page();
    test_plain_get_serves_the_page();
    test_upgrade_and_receiver_state();
    test_link_health_reports_this_clients_own_counters();
    test_link_health_is_not_sent_when_unsubscribed();
    test_spectrum_wire_format();
    test_waterfall_wire_format();
    test_unsubscribed_stream_receives_nothing();
    test_resubscribe_replaces_the_whole_set();
    test_a_client_that_never_reads_drops_not_queues();
    test_no_cross_stream_interleaving_under_backpressure();
    test_ping_answered_by_pong();
    test_close_handshake();
    test_two_clients_are_independent();
    test_a_valid_tune_command_is_executed_and_reported_ok();
    test_a_malformed_command_is_refused_without_calling_the_handler();
    test_the_longest_result_is_whole();
    test_a_command_with_no_handler_set_reports_why();
    test_commands_are_never_dropped_while_state_updates_are();
    test_survey_spectrum_wire_format();
    test_survey_spectrum_with_no_bins_publishes_nothing();
    test_survey_state_wire_format();
    test_survey_marks_travel_by_name();
    test_survey_streams_are_not_sent_when_unsubscribed();
    test_the_position_goes_only_to_who_asks();
    test_fm_spectrum_wire_format();
    test_fm_audio_wire_format();
    test_fm_audio_spectrum_wire_format();
    test_fm_scatter_wire_format();
    test_scope_chart_wire_format();
    test_the_decode_switches_travel();
    test_tetra_chart_wire_format();
    test_srd_chart_wire_format();
    test_adsb_chart_wire_format();
    test_gsm_chart_wire_format();
    test_a_full_list_of_5g_cells_travels();
    test_a_full_list_of_lte_cells_travels();
    test_lte_chart_wire_format();
    test_fm_spectrum_with_no_bins_publishes_nothing();
    test_fm_state_wire_format();
    test_settings_state_says_what_apply_will_save();
    test_cal_state_says_what_is_staged();
    test_fm_streams_are_not_sent_when_unsubscribed();
    test_every_stream_name_can_be_subscribed_to();
    test_a_required_token_gates_the_plain_page();
    test_a_required_token_gates_the_upgrade();
    test_the_token_is_found_among_other_query_parameters();
    return check_report("the Viewer link over real loopback sockets");
}
