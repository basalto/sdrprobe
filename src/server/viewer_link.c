#define _POSIX_C_SOURCE 200809L

#include "server/viewer_link.h"

#include "runtime/debug_log.h"
#include "server/json_writer.h"
#include "server/wire_bytes.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include "viewer_page.h"

static int set_nonblocking(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);

    if (flags < 0)
        return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

int viewer_link_open(struct viewer_link *link, uint16_t port,
                     uint32_t bind_addr, const char *required_token) {
    struct sockaddr_in addr;
    int one = 1;
    int i;

    memset(link, 0, sizeof(*link));
    for (i = 0; i < VIEWER_LINK_MAX_CLIENTS; i++) {
        link->clients[i].state = VIEWER_CLIENT_CLOSED;
        link->clients[i].fd = -1;
    }
    link->required_token = required_token;

    link->listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (link->listen_fd < 0) {
        perror("viewer_link: socket");
        return -1;
    }
    setsockopt(link->listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    /* ADR-0027's amendment: the caller decides now, and options.c is the
       one place that decides it may only be something other than
       INADDR_LOOPBACK when `required_token` is also set. */
    addr.sin_addr.s_addr = htonl(bind_addr);
    addr.sin_port = htons(port);

    if (bind(link->listen_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("viewer_link: bind");
        close(link->listen_fd);
        link->listen_fd = -1;
        return -1;
    }
    if (listen(link->listen_fd, 8) < 0) {
        perror("viewer_link: listen");
        close(link->listen_fd);
        link->listen_fd = -1;
        return -1;
    }
    if (set_nonblocking(link->listen_fd) < 0) {
        perror("viewer_link: fcntl");
        close(link->listen_fd);
        link->listen_fd = -1;
        return -1;
    }
    return 0;
}

/*
 * Decimal SI, matching AGENTS.md's units convention: KB at 1000 bytes,
 * MB at 1e6, never KiB/MiB and never a silent /1024 wearing a "KB" label.
 * A fixed static buffer rather than an allocation -- this is a diagnostic
 * line, one call site, printed and used immediately.
 */
static const char *format_bytes_decimal(double bytes) {
    static char buf[32];

    if (bytes >= 1e6)
        snprintf(buf, sizeof(buf), "%.2f MB", bytes / 1e6);
    else
        snprintf(buf, sizeof(buf), "%.1f KB", bytes / 1e3);
    return buf;
}

/*
 * Ticket 05's own falsifiability criterion: without this, "a slow Viewer
 * stays current" and "a fast Viewer misses nothing" are both unmeasurable
 * claims. Printed once, when a client disconnects (voluntarily or by
 * protocol fault) and again for anything still open at
 * viewer_link_close() -- both routes go through client_close(), which is
 * also where the counters this reads are about to be zeroed, so there is
 * exactly one place a client's lifetime stats can still be read.
 */
static void report_client_stats(int fd, const struct viewer_client *c) {
    int s;

    if (c->state == VIEWER_CLIENT_CLOSED)
        return;
    fprintf(stderr, "viewer link: client fd %d disconnecting, send queue "
                    "high-water %s\n",
            fd, format_bytes_decimal(c->send_queue_high_water));
    for (s = 0; s < VIEWER_STREAM_COUNT; s++) {
        const struct viewer_stream_slot *slot = &c->slot[s];

        fprintf(stderr, "  %-14s sent %llu dropped %llu\n", viewer_stream_info(s)->name,
                (unsigned long long)slot->sent_count,
                (unsigned long long)slot->dropped_count);
    }
}

static void client_close(struct viewer_client *c) {
    int fd = c->fd;

    report_client_stats(fd, c);
    if (fd >= 0)
        close(fd);
    memset(c, 0, sizeof(*c));
    c->fd = -1;
    c->state = VIEWER_CLIENT_CLOSED;
}

void viewer_link_close(struct viewer_link *link) {
    int i;

    for (i = 0; i < VIEWER_LINK_MAX_CLIENTS; i++)
        if (link->clients[i].state != VIEWER_CLIENT_CLOSED)
            client_close(&link->clients[i]);
    if (link->listen_fd >= 0)
        close(link->listen_fd);
    link->listen_fd = -1;
}

int viewer_link_client_count(const struct viewer_link *link) {
    int i, n = 0;

    for (i = 0; i < VIEWER_LINK_MAX_CLIENTS; i++)
        if (link->clients[i].state != VIEWER_CLIENT_CLOSED)
            n++;
    return n;
}

void viewer_link_set_command_handler(struct viewer_link *link,
                                     viewer_command_handler handler,
                                     void *ctx) {
    link->command_handler = handler;
    link->command_handler_ctx = ctx;
}

/*
 * A short, bounded best-effort send for the handshake response and an HTTP
 * header -- both small, one-shot, and written to a socket whose kernel send
 * buffer has nothing else queued yet. Not the streaming path:
 * that is try_flush_slot(), which never blocks and never retries beyond
 * one poll cycle.
 *
 * Every send() in this file passes MSG_NOSIGNAL. Without it, sending on a
 * socket the peer has already reset raises SIGPIPE, whose default
 * disposition kills the whole process -- so an operator's server/web session
 * on a live receiver used to die the moment a browser tab was closed
 * mid-stream, taking the acquisition down with it. MSG_NOSIGNAL turns
 * that into an ordinary send() failure (errno EPIPE), which the existing
 * error handling in try_flush_slot() and here already treats as "close
 * this one client" -- nothing else needed changing once the crash itself
 * was found.
 */
static int send_best_effort(int fd, const void *data, size_t len) {
    const char *p = data;
    int attempts = 0;

    while (len > 0 && attempts < 1000) {
        ssize_t n = send(fd, p, len, MSG_NOSIGNAL);

        if (n > 0) {
            p += n;
            len -= (size_t)n;
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            attempts++;
            continue;
        }
        return -1;
    }
    return len == 0 ? 0 : -1;
}

/*
 * Whether `req`'s path carries `?token=<link->required_token>` -- an
 * exact byte match, nothing URL-decoded, on the same principle
 * websocket.h's own header comment states about itself: this is not a
 * URL parser and must not become one. A token meant to survive this
 * check has to be safe unescaped in a URL (letters, digits, `-`, `_`);
 * `viewer_session.c` is the one place that generates one, and does so
 * accordingly.
 *
 * Always true when `link->required_token` is NULL -- the ADR-0027
 * default, where the bind address is still the whole boundary and
 * nothing here has anything to check.
 */
static int token_authorized(const struct viewer_link *link,
                            const struct websocket_request *req) {
    size_t token_len;
    const char *q;
    size_t remaining;

    if (!link->required_token)
        return 1;
    token_len = strlen(link->required_token);
    q = memchr(req->path, '?', req->path_len);
    if (!q)
        return 0;
    remaining = (size_t)(req->path + req->path_len - q - 1);
    q++;
    while (remaining > 0) {
        const char *amp = memchr(q, '&', remaining);
        size_t pair_len = amp ? (size_t)(amp - q) : remaining;

        if (pair_len > 6 && memcmp(q, "token=", 6) == 0 &&
            pair_len - 6 == token_len &&
            memcmp(q + 6, link->required_token, token_len) == 0)
            return 1;
        if (!amp)
            break;
        remaining -= pair_len + 1;
        q = amp + 1;
    }
    return 0;
}

/* The one response a request without a valid token gets, upgrade or
   plain page alike -- refused before either happens, not served a page
   whose own WebSocket connection would then fail anyway. */
static void refuse_unauthorized(struct viewer_client *c) {
    static const char body[] = "401 Unauthorized: missing or wrong ?token=\n";
    char header[160];
    int header_len = snprintf(header, sizeof(header),
                              "HTTP/1.1 401 Unauthorized\r\n"
                              "Content-Type: text/plain; charset=utf-8\r\n"
                              "Content-Length: %zu\r\n"
                              "Connection: close\r\n\r\n",
                              sizeof(body) - 1);

    if (send_best_effort(c->fd, header, (size_t)header_len) == 0)
        send_best_effort(c->fd, body, sizeof(body) - 1);
    client_close(c);
}

/*
 * As much of the page as the socket takes, the rest when it is writable
 * again. The page outgrew a kernel send buffer, and spinning on a full one
 * gave up part way: a browser slow to read got half a script and drew nothing.
 */
static void flush_page(struct viewer_client *c) {
    const size_t length = sizeof(VIEWER_PAGE_HTML) - 1;

    while (c->page_sent < length) {
        ssize_t n = send(c->fd, VIEWER_PAGE_HTML + c->page_sent,
                         length - c->page_sent, MSG_NOSIGNAL);

        if (n > 0)
            c->page_sent += (size_t)n;
        else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            return;
        else
            break;
    }
    client_close(c);
}

static void serve_page(struct viewer_client *c) {
    char header[256];
    int header_len = snprintf(header, sizeof(header),
                              "HTTP/1.1 200 OK\r\n"
                              "Content-Type: text/html; charset=utf-8\r\n"
                              "Content-Length: %zu\r\n"
                              "Connection: close\r\n\r\n",
                              sizeof(VIEWER_PAGE_HTML) - 1);

    if (send_best_effort(c->fd, header, (size_t)header_len) < 0) {
        client_close(c);
        return;
    }
    c->state = VIEWER_CLIENT_PAGE;
    c->page_sent = 0;
    flush_page(c);
}

static void serve_upgrade(struct viewer_client *c,
                         const struct websocket_request *req) {
    const struct websocket_header *key =
        websocket_request_header(req, "Sec-WebSocket-Key");
    char key_copy[256];
    char accept[64];
    char response[256];
    int response_len;

    if (!key || key->value_len >= sizeof(key_copy)) {
        client_close(c);
        return;
    }
    memcpy(key_copy, key->value, key->value_len);
    key_copy[key->value_len] = '\0';
    if (websocket_accept_value(key_copy, accept, sizeof(accept)) == 0) {
        client_close(c);
        return;
    }
    response_len = snprintf(response, sizeof(response),
                            "HTTP/1.1 101 Switching Protocols\r\n"
                            "Upgrade: websocket\r\n"
                            "Connection: Upgrade\r\n"
                            "Sec-WebSocket-Accept: %s\r\n\r\n",
                            accept);
    if (send_best_effort(c->fd, response, (size_t)response_len) < 0) {
        client_close(c);
        return;
    }
    c->state = VIEWER_CLIENT_OPEN;
    c->handshake_have = 0;
}

static void handle_handshake_data(struct viewer_link *link,
                                  struct viewer_client *c) {
    struct websocket_request req;
    int consumed = websocket_request_parse(c->handshake_buf, c->handshake_have,
                                           &req);

    if (consumed == 0)
        return; /* not a complete header block yet */
    if (consumed < 0 || c->handshake_have >= sizeof(c->handshake_buf)) {
        client_close(c);
        return;
    }
    /* Checked before either branch below: a request refused here never
       gets the upgrade response or the page, rather than being served a
       page whose own WebSocket open would fail moments later. */
    if (!token_authorized(link, &req)) {
        refuse_unauthorized(c);
        return;
    }
    if (websocket_request_is_upgrade(&req))
        serve_upgrade(c, &req);
    else
        serve_page(c); /* closes the connection once it is sent */
}

/* Forget sound nobody should hear now. A message already part sent has to
   finish; one that has not started goes too. */
static void drop_sound(struct viewer_client *c) {
    struct viewer_stream_slot *slot = &c->slot[VIEWER_STREAM_FM_SOUND];

    c->sound.count = 0;
    if (slot->sent == 0)
        slot->length = 0;
}

/* "subscribe spectrum waterfall" -- a fresh line replaces the whole
   subscription set (an empty one clears it), never accumulates one stream
   at a time, so a client that changes its mind cannot end up subscribed to
   something it meant to drop. */
static void handle_subscribe_line(struct viewer_client *c, const char *line,
                                  size_t len) {
    size_t i = 0;
    int wanted[VIEWER_STREAM_COUNT];

    memset(wanted, 0, sizeof(wanted));
    while (i < len && line[i] != ' ')
        i++; /* skip the "subscribe" word itself */
    while (i < len) {
        size_t start;

        while (i < len && line[i] == ' ')
            i++;
        start = i;
        while (i < len && line[i] != ' ')
            i++;
        if (i > start) {
            size_t tok_len = i - start;
            int s;

            /*
             * Against the stream table itself rather than a hand-written
             * branch per name. `command_result` is in that table and is
             * matched here like any other: a client may not usefully
             * unsubscribe from it (results are pushed whether asked for or
             * not, ticket 06), but refusing the *name* would be a second
             * rule nobody stated, and accepting it costs nothing.
             */
            for (s = 0; s < VIEWER_STREAM_COUNT; s++)
                if (strlen(viewer_stream_info(s)->name) == tok_len &&
                    memcmp(line + start, viewer_stream_info(s)->name, tok_len) == 0) {
                    wanted[s] = 1;
                    break;
                }
        }
    }
    memcpy(c->subscribed, wanted, sizeof(wanted));
    if (!wanted[VIEWER_STREAM_FM_SOUND])
        drop_sound(c);
    if (debug_log_active()) {
        /* Every stream name, space-separated, plus the terminator, sized
           from the enum rather than from today's names -- see
           VIEWER_SUBSCRIPTION_SUMMARY_MAX. This was 64, then 160, and both
           were right when written and truncating two streams later. */
        char summary[VIEWER_SUBSCRIPTION_SUMMARY_MAX] = "";
        int s;

        for (s = 0; s < VIEWER_STREAM_COUNT; s++)
            if (wanted[s]) {
                if (summary[0])
                    strncat(summary, " ", sizeof(summary) - strlen(summary) - 1);
                strncat(summary, viewer_stream_info(s)->name,
                       sizeof(summary) - strlen(summary) - 1);
            }
        debug_log_write("viewer", "client fd %d subscribed: %s", c->fd,
                        summary[0] ? summary : "(nothing)");
    }
}

static int starts_with_word(const char *data, size_t len, const char *word) {
    size_t word_len = strlen(word);

    if (len < word_len)
        return 0;
    if (memcmp(data, word, word_len) != 0)
        return 0;
    return len == word_len || data[word_len] == ' ';
}

/* How much of a command and of a reason is quoted back. The rest of a result
   is under 64 bytes, so one fits its queue whatever was typed. */
#define COMMAND_QUOTED_MAX 95
#define REASON_QUOTED_MAX 159
typedef char a_result_fits[COMMAND_QUOTED_MAX + REASON_QUOTED_MAX + 64 <
                                   VIEWER_COMMAND_RESULT_JSON_MAX ? 1 : -1];

static size_t build_command_result_json(char *out, size_t out_cap,
                                        const char *command, size_t command_len,
                                        int ok, const char *error) {
    struct json_writer w;

    json_begin(&w, out, out_cap);
    json_open(&w, NULL, '{');
    json_string(&w, "type", "command_result");
    json_clipped(&w, "command", command, command_len, COMMAND_QUOTED_MAX);
    json_bool(&w, "ok", ok);
    if (error)
        json_clipped(&w, "error", error, strlen(error), REASON_QUOTED_MAX);
    else
        json_value(&w, "error", "null");
    json_close(&w, '}');
    return json_length(&w);
}

/*
 * If the command-result slot is free and something is queued, this is
 * the only place a queued result is ever loaded into it -- called right
 * after enqueuing (the common case: nothing else pending) and once more
 * at the end of flush_client() (the case that matters: an earlier result
 * was still in flight when this one queued behind it, and has just
 * finished). Unlike every other stream's slot, this one is never
 * replaced by a fresher message -- only ever advanced to the next one in
 * line, which is the whole of what "reliable and ordered" means here.
 */
static void load_command_result_into_slot(struct viewer_client *c) {
    struct viewer_stream_slot *slot = &c->slot[VIEWER_STREAM_COMMAND_RESULT];
    size_t frame_len;
    int idx;

    if (slot->length > 0 || c->result_queue_count == 0)
        return;
    idx = c->result_queue_head;
    frame_len = websocket_frame_encode(slot->data, sizeof(slot->data), 1,
                                       WEBSOCKET_OP_TEXT,
                                       (const uint8_t *)c->result_queue[idx],
                                       (size_t)c->result_queue_len[idx]);
    c->result_queue_head = (idx + 1) % VIEWER_COMMAND_RESULT_QUEUE_DEPTH;
    c->result_queue_count--;
    if (frame_len == 0)
        return; /* cannot happen: the slot is sized for the worst case */
    slot->length = frame_len;
    slot->sent = 0;
}

/* The next piece of a listener's sound into its slot, when that is free. */
static void load_sound_into_slot(struct viewer_client *c) {
    struct viewer_stream_slot *slot = &c->slot[VIEWER_STREAM_FM_SOUND];
    struct viewer_sound_queue *q = &c->sound;
    uint8_t payload[VIEWER_LINK_HEADER_BYTES + sizeof(float) +
                    VIEWER_SOUND_MESSAGE_FRAMES * 4];
    uint8_t *p = payload;
    size_t count = q->count, k;

    if (slot->length > 0 || count == 0)
        return;
    if (count > VIEWER_SOUND_MESSAGE_FRAMES)
        count = VIEWER_SOUND_MESSAGE_FRAMES;
    p[0] = VIEWER_LINK_PROTOCOL_VERSION;
    p[1] = (uint8_t)viewer_stream_info(VIEWER_STREAM_FM_SOUND)->message_type;
    p = put_u16le(p + 2, 0);
    p = put_u32le(p, q->tuning_generation);
    p = put_u64le(p, q->at_ms);
    p = put_u32le(p, (uint32_t)count);
    p = put_floats_le(p, &q->rate_hz, 1);
    for (k = 0; k < count; k++) {
        size_t at = (q->head + k) % VIEWER_SOUND_QUEUE_FRAMES;

        p = put_u16le(p, (uint16_t)q->frames[at * 2]);
        p = put_u16le(p, (uint16_t)q->frames[at * 2 + 1]);
    }
    q->head = (q->head + count) % VIEWER_SOUND_QUEUE_FRAMES;
    q->count -= count;
    slot->length = websocket_frame_encode(slot->data, sizeof(slot->data), 1,
                                          WEBSOCKET_OP_BINARY, payload,
                                          (size_t)(p - payload));
    slot->sent = 0;
}

static void enqueue_command_result(struct viewer_client *c, const char *json,
                                   size_t json_len) {
    int idx;

    if (json_len >= VIEWER_COMMAND_RESULT_JSON_MAX)
        json_len = VIEWER_COMMAND_RESULT_JSON_MAX - 1;
    if (c->result_queue_count >= VIEWER_COMMAND_RESULT_QUEUE_DEPTH) {
        /* The documented bound (viewer_link.h): far past any human-paced
           command stream this ticket is for. Refusing to enqueue a 17th
           pending result is the honest choice over silently discarding
           one to make room for it. */
        return;
    }
    idx = (c->result_queue_head + c->result_queue_count) %
        VIEWER_COMMAND_RESULT_QUEUE_DEPTH;
    memcpy(c->result_queue[idx], json, json_len);
    c->result_queue[idx][json_len] = '\0';
    c->result_queue_len[idx] = (int)json_len;
    c->result_queue_count++;
    load_command_result_into_slot(c);
}

/*
 * The inbound half of ticket 06: a text line that is not a subscription
 * is a command. `viewer_command.h` owns what it says; this decides what
 * happens to the answer -- parsed but refused (a malformed line, quoting
 * the parser's own reason), parsed and executed (via whatever
 * `viewer_link_set_command_handler()` wired in -- `retune_receiver()`,
 * in production, through `viewer_session.c`), or parsed with nowhere to
 * send it (no handler set at all, which a unit check can exercise
 * without a receiver).
 */
static void dispatch_command_line(struct viewer_link *link, struct viewer_client *c,
                                  const char *line, size_t len) {
    struct viewer_command cmd;
    char error[160];
    char json[VIEWER_COMMAND_RESULT_JSON_MAX];
    size_t json_len;
    int ok;

    if (viewer_command_parse(line, len, &cmd, error, sizeof(error)) < 0) {
        json_len = build_command_result_json(json, sizeof(json), line, len, 0,
                                             error);
        enqueue_command_result(c, json, json_len);
        return;
    }
    if (link->command_handler) {
        ok = link->command_handler(link->command_handler_ctx, &cmd, error,
                                   sizeof(error)) == 0;
    } else {
        snprintf(error, sizeof(error), "no receiver attached to this link");
        ok = 0;
    }
    json_len = build_command_result_json(json, sizeof(json), line, len, ok,
                                         ok ? NULL : error);
    enqueue_command_result(c, json, json_len);
}

/*
 * Whether a stream's slot may be overwritten with a new message.
 *
 * A message that has not started sending (`sent == 0`) is safe to replace
 * outright -- the client has seen none of its bytes. A message that is
 * only *partially* sent is not: once any byte of a WebSocket frame has
 * reached the kernel's send buffer, the rest of that exact frame must
 * follow it, because a byte stream carries no boundary a client could
 * resynchronize on if it stopped partway and a different frame's bytes
 * came next. That was a real bug here, caught by the CLI Viewer emulator
 * (scripts/viewer_client.py)'s --slow mode: a slow client accumulates
 * partially-sent messages (that is what "slow" means), and every publish
 * during that window was clobbering the in-flight buffer, splicing two
 * frames' bytes together into something no decoder could parse.
 *
 * Either way a replaced-or-would-replace message counts as dropped -- the
 * ticket's "updates dropped" is about the Viewer never seeing it, and that
 * is equally true whether the old one was thrown away or the new one was.
 */
static int slot_ready_for_new_message(struct viewer_stream_slot *slot) {
    if (slot->length == 0)
        return 1;
    slot->dropped_count++;
    return slot->sent == 0;
}

static void try_flush_slot(struct viewer_client *c, enum viewer_stream stream) {
    struct viewer_stream_slot *slot = &c->slot[stream];
    int queued = 0;

    if (slot->length == 0 || slot->sent >= slot->length)
        return;
    for (;;) {
        ssize_t n = send(c->fd, slot->data + slot->sent,
                        slot->length - slot->sent, MSG_NOSIGNAL);
        if (n > 0) {
            slot->sent += (size_t)n;
            if (slot->sent >= slot->length) {
                /* Fully sent: stop, rather than loop back into another
                   send() of the now-empty remainder -- send(fd, p, 0, 0)
                   returns 0, which is neither the success case above nor
                   EAGAIN below, and was being read as a hard failure. */
                slot->length = 0;
                slot->sent = 0;
                slot->sent_count++;
                break;
            }
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            break;
        client_close(c);
        return;
    }
    if (ioctl(c->fd, TIOCOUTQ, &queued) == 0 &&
        queued > c->send_queue_high_water)
        c->send_queue_high_water = queued;
}

static void handle_open_data(struct viewer_link *link, struct viewer_client *c) {
    for (;;) {
        struct websocket_frame frame;
        long consumed = websocket_frame_decode(c->read_buf, c->read_have,
                                               &frame);

        if (consumed == 0)
            return;
        if (consumed < 0) {
            client_close(c);
            return;
        }
        if (frame.opcode == WEBSOCKET_OP_PING) {
            uint8_t pong[256];
            size_t pong_len = websocket_pong_for(pong, sizeof(pong),
                                                 frame.payload,
                                                 frame.payload_len);

            if (pong_len > 0)
                send_best_effort(c->fd, pong, pong_len);
        } else if (frame.opcode == WEBSOCKET_OP_CLOSE) {
            uint8_t reply[8];
            size_t reply_len = websocket_close_frame(reply, sizeof(reply),
                                                      1000);

            send_best_effort(c->fd, reply, reply_len);
            client_close(c);
            return;
        } else if (frame.opcode != WEBSOCKET_OP_PONG) {
            int opcode;
            const uint8_t *data;
            size_t len;
            int fed = websocket_message_feed(&c->assembler, &frame, &opcode,
                                             &data, &len);

            if (fed < 0) {
                client_close(c);
                return;
            }
            if (fed == 1 && opcode == WEBSOCKET_OP_TEXT) {
                if (starts_with_word((const char *)data, len, "subscribe"))
                    handle_subscribe_line(c, (const char *)data, len);
                else
                    dispatch_command_line(link, c, (const char *)data, len);
            }
        }

        memmove(c->read_buf, c->read_buf + consumed,
               c->read_have - (size_t)consumed);
        c->read_have -= (size_t)consumed;
    }
}

static void handle_readable(struct viewer_link *link, struct viewer_client *c) {
    if (c->state == VIEWER_CLIENT_HANDSHAKING) {
        ssize_t n;

        if (c->handshake_have >= sizeof(c->handshake_buf)) {
            client_close(c);
            return;
        }
        n = recv(c->fd, c->handshake_buf + c->handshake_have,
                sizeof(c->handshake_buf) - c->handshake_have, 0);
        if (n <= 0) {
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
                return;
            client_close(c);
            return;
        }
        c->handshake_have += (size_t)n;
        handle_handshake_data(link, c);
    } else if (c->state == VIEWER_CLIENT_OPEN) {
        ssize_t n;

        if (c->read_have >= sizeof(c->read_buf)) {
            client_close(c); /* a frame too large for this link */
            return;
        }
        n = recv(c->fd, c->read_buf + c->read_have,
                sizeof(c->read_buf) - c->read_have, 0);
        if (n <= 0) {
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
                return;
            client_close(c);
            return;
        }
        c->read_have += (size_t)n;
        handle_open_data(link, c);
    }
}

/*
 * Linux auto-tunes a socket's send buffer up as it goes, and measured
 * against this link's traffic that reaches multiple megabytes -- a
 * deliberately unread client here still had 4.6 MB of fully-formed
 * messages sitting in the kernel's buffer after four seconds, none of
 * them ever reaching the one-pending-per-stream logic above because the
 * kernel was silently doing the queueing this link exists not to do.
 * ADR-0002's freshness rule is enforced by this module refusing to hold
 * more than one unsent message per stream, and that refusal is only ever
 * consulted once `send()` actually returns EAGAIN -- so the kernel buffer
 * has to be kept small enough that it does, not left at whatever a
 * general-purpose default auto-tunes to. 256 KiB comfortably holds one
 * full round of all three streams' worst case (spectrum's ~131 KB is the
 * largest single message) so a keeping-up client is never fragmented by
 * it, while a client stalled for even a few hundred milliseconds fills it
 * and starts seeing exactly the drop-and-replace behaviour this is for.
 */
#define VIEWER_LINK_CLIENT_SNDBUF (256 * 1024)

static void accept_new(struct viewer_link *link) {
    for (;;) {
        int fd = accept(link->listen_fd, NULL, NULL);
        int i;
        struct viewer_client *slot = NULL;
        int sndbuf = VIEWER_LINK_CLIENT_SNDBUF;

        if (fd < 0)
            return; /* EAGAIN: nothing more pending */
        set_nonblocking(fd);
        setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sndbuf, sizeof(sndbuf));
        for (i = 0; i < VIEWER_LINK_MAX_CLIENTS; i++)
            if (link->clients[i].state == VIEWER_CLIENT_CLOSED) {
                slot = &link->clients[i];
                break;
            }
        if (!slot) {
            close(fd); /* no room; a Viewer link this ticket does not size
                          past VIEWER_LINK_MAX_CLIENTS for */
            continue;
        }
        memset(slot, 0, sizeof(*slot));
        slot->fd = fd;
        slot->state = VIEWER_CLIENT_HANDSHAKING;
        slot->inflight_stream = -1;
        debug_log_write("viewer", "client fd %d connected", fd);
    }
}

/*
 * The three streams share one socket, so "flush whatever is pending" has
 * to mean one frame at a time, not one stream at a time. A stream that
 * only partly reached the wire on an earlier call is finished first,
 * and nothing else is attempted until it is -- discovered by the
 * raw-byte diagnostic this ticket asked for, in the --slow scenario
 * that scenario exists to exercise: with the slow client not draining
 * the socket, spectrum and receiver_state (both replaceable while
 * `sent == 0`) kept refreshing every block while a partially-sent
 * waterfall frame sat waiting for room, and the moment the socket had
 * room again the old per-stream loop sent spectrum's *whole* fresh
 * frame before returning to finish waterfall's leftover bytes --
 * splicing a foreign frame into the middle of another one's payload,
 * which is corruption no per-frame length or checksum can express.
 */
static void flush_client(struct viewer_client *c) {
    int stream;

    if (c->inflight_stream >= 0) {
        struct viewer_stream_slot *slot = &c->slot[c->inflight_stream];
        size_t was_pending = slot->length - slot->sent;
        int cleared_stream = c->inflight_stream;

        try_flush_slot(c, (enum viewer_stream)c->inflight_stream);
        if (c->state == VIEWER_CLIENT_CLOSED)
            return;
        if (slot->length > slot->sent)
            return; /* still not on the wire; nothing else may go ahead of it */
        /* try_flush_slot() already zeroed length/sent on completion, so
           the remaining count has to be captured before calling it. */
        debug_log_write("viewer", "client fd %d stream %s stall cleared "
                        "(%zu bytes were still pending)",
                        c->fd, viewer_stream_info(cleared_stream)->name, was_pending);
        c->inflight_stream = -1;
        /* Ticket 06: the one stream with a queue behind its slot rather
           than a fresher message replacing it -- if another result was
           waiting, this is what loads it in to go out next. */
        if (cleared_stream == VIEWER_STREAM_COMMAND_RESULT)
            load_command_result_into_slot(c);
        load_sound_into_slot(c);
    }
    for (stream = 0; stream < VIEWER_STREAM_COUNT; stream++) {
        struct viewer_stream_slot *slot = &c->slot[stream];

        if (slot->length <= slot->sent)
            continue;
        try_flush_slot(c, (enum viewer_stream)stream);
        if (c->state == VIEWER_CLIENT_CLOSED)
            return;
        if (slot->length > slot->sent) {
            debug_log_write("viewer", "client fd %d stream %s stalled at "
                            "%zu/%zu bytes",
                            c->fd, viewer_stream_info(stream)->name, slot->sent,
                            slot->length);
            c->inflight_stream = stream;
            return; /* blocked on this one; the rest wait for next time */
        }
        if (stream == VIEWER_STREAM_COMMAND_RESULT)
            load_command_result_into_slot(c);
        load_sound_into_slot(c);
    }
}

void viewer_link_poll(struct viewer_link *link, int timeout_ms) {
    fd_set read_set, write_set;
    int max_fd = link->listen_fd;
    struct timeval tv;
    int i;

    FD_ZERO(&read_set);
    FD_ZERO(&write_set);
    FD_SET(link->listen_fd, &read_set);

    for (i = 0; i < VIEWER_LINK_MAX_CLIENTS; i++) {
        struct viewer_client *c = &link->clients[i];
        int stream;
        int pending = 0;

        if (c->state == VIEWER_CLIENT_CLOSED)
            continue;
        if (c->state == VIEWER_CLIENT_PAGE)
            pending = 1;    /* and nothing it says is read */
        else
            FD_SET(c->fd, &read_set);
        for (stream = 0; stream < VIEWER_STREAM_COUNT; stream++)
            if (c->slot[stream].length > c->slot[stream].sent)
                pending = 1;
        if (pending)
            FD_SET(c->fd, &write_set);
        if (c->fd > max_fd)
            max_fd = c->fd;
    }

    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    if (select(max_fd + 1, &read_set, &write_set, NULL, &tv) < 0)
        return; /* EINTR or similar; the caller's next poll tries again */

    if (FD_ISSET(link->listen_fd, &read_set))
        accept_new(link);

    for (i = 0; i < VIEWER_LINK_MAX_CLIENTS; i++) {
        struct viewer_client *c = &link->clients[i];

        if (c->state == VIEWER_CLIENT_CLOSED)
            continue;
        if (FD_ISSET(c->fd, &read_set))
            handle_readable(link, c);
        if (c->state == VIEWER_CLIENT_CLOSED)
            continue;
        if (FD_ISSET(c->fd, &write_set)) {
            if (c->state == VIEWER_CLIENT_PAGE)
                flush_page(c);
            else
                flush_client(c);
        }
    }
}

int viewer_link_wanted(const struct viewer_link *link,
                       enum viewer_stream stream) {
    int i;

    for (i = 0; i < VIEWER_LINK_MAX_CLIENTS; i++)
        if (link->clients[i].state == VIEWER_CLIENT_OPEN &&
            link->clients[i].subscribed[stream])
            return 1;
    return 0;
}

/*
 * One message into one client's slot. It replaces one that has not started to
 * go out, which counts as dropped (slot_ready_for_new_message()).
 *
 * It queues and never sends. Every send() is viewer_link_poll()'s, which knows
 * from select() that the socket has room and from flush_client() whose turn it
 * is, so that no two frames are mixed on one connection.
 */
static void queue_message(struct viewer_client *c, enum viewer_stream stream,
                          const uint8_t *payload, size_t length) {
    struct viewer_stream_slot *slot = &c->slot[stream];

    if (!slot_ready_for_new_message(slot))
        return;
    slot->length = websocket_frame_encode(
        slot->data, sizeof(slot->data), 1,
        viewer_stream_info(stream)->message_type ? WEBSOCKET_OP_BINARY
                                                 : WEBSOCKET_OP_TEXT,
        payload, length);
    slot->sent = 0;
}

/* The link's health as one client sees it: its own counts, of every stream. */
static long health_message(const struct viewer_client *c,
                           const struct viewer_models *m, uint8_t *out,
                           size_t cap) {
    struct json_writer w;
    size_t length;
    int s;

    json_begin(&w, (char *)out, cap);
    json_open(&w, NULL, '{');
    json_string(&w, "type", "link_health");
    json_value(&w, "timestamp_ms", "%llu", (unsigned long long)m->now_ms);
    json_value(&w, "server_cpu_percent", "%.2f", m->server_cpu_percent);
    json_value(&w, "send_queue_high_water", "%d", c->send_queue_high_water);
    json_open(&w, "streams", '{');
    for (s = 0; s < VIEWER_STREAM_COUNT; s++) {
        json_open(&w, viewer_stream_info(s)->name, '{');
        json_value(&w, "sent", "%llu",
                   (unsigned long long)c->slot[s].sent_count);
        json_value(&w, "dropped", "%llu",
                   (unsigned long long)c->slot[s].dropped_count);
        json_close(&w, '}');
    }
    json_close(&w, '}');
    json_close(&w, '}');
    length = json_length(&w);
    return length ? (long)length : VIEWER_MESSAGE_TOO_LONG;
}

/* Said once for each stream: the next block will most likely be as long. */
static void report_too_long(struct viewer_link *link,
                            enum viewer_stream stream) {
    const char *name = viewer_stream_info(stream)->name;

    if (link->too_long[stream]++)
        return;
    fprintf(stderr, "viewer link: %s is longer than the %d bytes a message "
                    "may be, and is not sent\n",
            name, VIEWER_STREAM_MESSAGE_MAX);
    debug_log_write("viewer", "%s is over %d bytes and is not sent", name,
                    VIEWER_STREAM_MESSAGE_MAX);
}

void viewer_link_publish(struct viewer_link *link, enum viewer_stream stream,
                         const struct viewer_models *models) {
    static uint8_t payload[VIEWER_STREAM_MESSAGE_MAX];
    int each = stream == VIEWER_STREAM_LINK_HEALTH;
    long length = 0;
    int i;

    if (!viewer_link_wanted(link, stream))
        return;
    if (!each)
        length = viewer_message_build(stream, models, payload,
                                      sizeof(payload));
    for (i = 0; i < VIEWER_LINK_MAX_CLIENTS; i++) {
        struct viewer_client *c = &link->clients[i];

        if (c->state != VIEWER_CLIENT_OPEN || !c->subscribed[stream])
            continue;
        if (each)
            length = health_message(c, models, payload, sizeof(payload));
        if (length == VIEWER_MESSAGE_TOO_LONG) {
            report_too_long(link, stream);
            return;
        }
        if (length > 0)
            queue_message(c, stream, payload, (size_t)length);
    }
}

void viewer_link_publish_fm_sound(struct viewer_link *link,
                                  const int16_t *frames, size_t count,
                                  double rate_hz, uint32_t tuning_generation,
                                  uint64_t now_ms) {
    int i;

    if (count > VIEWER_SOUND_QUEUE_FRAMES)
        return;
    for (i = 0; i < VIEWER_LINK_MAX_CLIENTS; i++) {
        struct viewer_client *c = &link->clients[i];
        struct viewer_sound_queue *q = &c->sound;
        size_t k;

        if (c->state != VIEWER_CLIENT_OPEN ||
            !c->subscribed[VIEWER_STREAM_FM_SOUND])
            continue;
        if (q->tuning_generation != tuning_generation ||
            q->rate_hz != (float)rate_hz)
            drop_sound(c);
        if (q->count + count > VIEWER_SOUND_QUEUE_FRAMES) {
            c->slot[VIEWER_STREAM_FM_SOUND].dropped_count++;
            drop_sound(c);
        }
        q->tuning_generation = tuning_generation;
        q->rate_hz = (float)rate_hz;
        q->at_ms = now_ms;
        for (k = 0; k < count; k++) {
            size_t at = (q->head + q->count + k) % VIEWER_SOUND_QUEUE_FRAMES;

            q->frames[at * 2] = frames[k * 2];
            q->frames[at * 2 + 1] = frames[k * 2 + 1];
        }
        q->count += count;
        load_sound_into_slot(c);
    }
}
