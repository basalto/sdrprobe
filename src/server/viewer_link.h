#ifndef VIEWER_LINK_H
#define VIEWER_LINK_H

#include <stddef.h>
#include <stdint.h>

#include "server/viewer_command.h"
#include "server/viewer_message.h"
#include "server/viewer_stream.h"
#include "server/websocket.h"

/*
 * The Viewer link (ADR-0027): every view model, pushed to loopback WebSocket
 * clients as State updates. This is where `websocket.c` (HTTP/1.1 and RFC 6455,
 * with nothing about sdrprobe) meets `viewer_message.c` (what each stream says,
 * with nothing about a network).
 *
 * Two rules from ADR-0027 are load-bearing here and nowhere softened:
 *
 * A State update is replaceable. At most one unsent message per client per
 * stream is kept; a newer publish overwrites an unsent one rather than
 * queueing behind it, and the overwritten one counts as dropped. This is
 * ADR-0002's freshness rule carried onto the wire, and it is why publishing
 * never blocks -- a slow Viewer falls behind on content, never on time.
 *
 * A subscription says what is sent, and not what is computed. Nothing goes
 * to a client for a stream it has not asked for; which decoder runs is
 * decided by the open tab, and the Scope's own path runs on every block.
 * See ADR-0027 as amended, and .scratch/web-visualization/issues/09-*.
 *
 * Arrays go down as binary frames and everything else as JSON; what is in
 * each is viewer_message.h's, and which streams there are is viewer_stream.h's.
 * The two things read from a client -- `subscribe <stream> ...` and
 * a command line (`tune <hz>`) -- are both whitespace-delimited lines,
 * on the same principle `src/core/capture_sidecar.h` states outright: this is
 * not a JSON parser and must not become one. `src/server/viewer_command.h` owns
 * what a command line actually says; this module only decides that a
 * line is one (anything that is not `subscribe ...`) and what happens to
 * its result.
 *
 * A third rule, ticket 06's own: a Viewer command is reliable and
 * ordered, unlike a State update. `command_result` does not follow the
 * replaceable-slot rule above -- it is a small FIFO per client instead,
 * because a dropped retune is not a stale picture, it is a receiver
 * pointed somewhere nobody asked for.
 *
 * ADR-0027's amendment, 2026-09-17: the bind address is no longer
 * unconditionally loopback. It is still the default, and still requires
 * nothing else when it is loopback -- reaching 127.0.0.1 already needs a
 * login on this machine, exactly as the ADR reasoned. Binding beyond it
 * (a LAN interface, `INADDR_ANY`) is now possible, and `options.c`
 * refuses that combination unless a shared-secret token accompanies it
 * (`--serve-token`), which every request must then carry as
 * `?token=...` in its path. A shared secret in a URL is a much weaker
 * boundary than "an account on this machine" -- no per-user identity, no
 * transport encryption, a token that leaks into browser history or a
 * proxy's access log is compromised until changed -- and this module
 * makes none of those claims for it; it is what the amendment decided is
 * enough for a trusted home LAN, not a substitute for real
 * authentication on a network that is not.
 */

/* -------------------------------------------------------------------- */
/* One connected client.                                                  */
/* -------------------------------------------------------------------- */

enum viewer_client_state {
    VIEWER_CLIENT_HANDSHAKING = 0, /* reading the HTTP upgrade request */
    VIEWER_CLIENT_OPEN,            /* the WebSocket is up */
    VIEWER_CLIENT_PAGE,            /* being sent the page, then closed */
    VIEWER_CLIENT_CLOSED           /* the slot is free */
};

struct viewer_stream_slot {
    uint8_t data[VIEWER_STREAM_MESSAGE_MAX + 16]; /* +WS frame header room */
    size_t length;   /* 0: nothing pending */
    size_t sent;     /* bytes of `data[0..length)` already written */
    uint64_t sent_count;
    uint64_t dropped_count;
};

/* How many command results (ticket 06) a client's own FIFO holds before
   this module refuses to enqueue another, and how large one JSON result
   text is allowed to be. Sized for a human typing commands, not for a
   sustained stream of them -- see viewer_link.c's enqueue_command_result(). */
#define VIEWER_COMMAND_RESULT_QUEUE_DEPTH 16
#define VIEWER_COMMAND_RESULT_JSON_MAX 352

/*
 * A listener's own queue of sound, behind its slot as the command results are
 * behind theirs: sound is ordered, so a new piece may not replace an unsent
 * one. It holds two seconds at the usual rate. A listener further behind than
 * that loses all of it and carries on from the newest, because sound played
 * late is no use and the queue has to end somewhere.
 */
#define VIEWER_SOUND_QUEUE_FRAMES 100000
/* The most one message carries, about a sixth of a second: a long one would
   hold up every other stream on this connection. */
#define VIEWER_SOUND_MESSAGE_FRAMES 8192
struct viewer_sound_queue {
    int16_t frames[VIEWER_SOUND_QUEUE_FRAMES * 2];
    size_t head;
    size_t count;
    float rate_hz;
    uint32_t tuning_generation;
    uint64_t at_ms;         /* when the newest of it was made */
};

struct viewer_client {
    enum viewer_client_state state;
    int fd;
    int subscribed[VIEWER_STREAM_COUNT];
    struct viewer_stream_slot slot[VIEWER_STREAM_COUNT];
    struct websocket_message_assembler assembler;

    /* The handshake's own small read buffer -- discarded once OPEN. */
    char handshake_buf[4096];
    size_t handshake_have;
    size_t page_sent;              /* how much of the page has gone */

    /* Bytes read off the wire once OPEN, awaiting a complete frame. */
    uint8_t read_buf[1 << 16];
    size_t read_have;

    /* The largest `ioctl(fd, TIOCOUTQ, ...)` this client's socket has
       reported: what ticket 05 calls the send buffer's high-water mark,
       and a fact about the kernel's own queue, not this module's one-slot
       one. */
    int send_queue_high_water;

    /*
     * Three streams, one socket: whichever stream is only partly on the
     * wire (slot[stream].sent > 0, < length) owns this connection's next
     * byte until it finishes. -1 when nothing is in flight. Without this,
     * a client one poll cycle behind can have its partially-sent frame
     * pre-empted by a *different*, fully-ready stream's frame -- both
     * write to the same fd, so the pre-emption does not queue behind the
     * partial send, it splices into the middle of it. See
     * viewer_link_poll()'s flush_client().
     */
    int inflight_stream;

    /*
     * Reliable, ordered results for ticket 06's commands -- a FIFO, not
     * a replaceable slot: `slot[VIEWER_STREAM_COMMAND_RESULT]` above
     * still carries whichever result is currently on the wire (or about
     * to be), following the exact same single-frame-in-flight discipline
     * every other stream does; this is the queue of ones not yet loaded
     * into it. 16 deep is headroom for a human typing commands, not a
     * tuned capacity -- see viewer_link.c's enqueue_command_result().
     */
    char result_queue[VIEWER_COMMAND_RESULT_QUEUE_DEPTH][VIEWER_COMMAND_RESULT_JSON_MAX];
    int result_queue_len[VIEWER_COMMAND_RESULT_QUEUE_DEPTH];
    int result_queue_head;
    int result_queue_count;

    struct viewer_sound_queue sound;
};

#define VIEWER_LINK_MAX_CLIENTS 8

/*
 * Executes one parsed command against the receiver -- the only place
 * this module reaches outside itself, and it reaches through an opaque
 * function pointer rather than a `struct app*`, the same seam
 * `device_backend.h` uses to keep hardware out of code that does not
 * need it. Returns 0 on success; on failure, writes a reason into
 * `error` (bounded by `error_cap`, always left NUL-terminated) --
 * expected to be `app->receiver_error` quoted, not a generic failure
 * (ticket 06's own acceptance criterion).
 */
typedef int (*viewer_command_handler)(void *ctx, const struct viewer_command *cmd,
                                      char *error, size_t error_cap);

struct viewer_link {
    int listen_fd;
    struct viewer_client clients[VIEWER_LINK_MAX_CLIENTS];
    viewer_command_handler command_handler;
    void *command_handler_ctx;
    /* How many messages of each stream were too long to send. */
    uint64_t too_long[VIEWER_STREAM_COUNT];
    /* ADR-0027's amendment of 2026-09-17: NULL (the default) means the
       bind address itself is still the whole authorization boundary,
       exactly as the ADR originally decided. Non-NULL means the caller
       chose to bind somewhere reachable beyond loopback and is relying on
       this instead -- every request, upgrade or plain page, must carry
       `?token=<this value>` in its path or is refused before it gets
       either. Not copied; the caller's string must outlive the link. */
    const char *required_token;
};

/*
 * Binds and listens on `port`, at `bind_addr` (host byte order --
 * `INADDR_LOOPBACK` for the original, unconditional default;
 * `INADDR_ANY` or a specific interface's address to reach beyond it).
 *
 * ADR-0027 originally read "this is not a configuration option here",
 * because the bind address was the *only* authorization check a Viewer
 * command had. Its 2026-09-17 amendment is what makes this a parameter
 * at all: binding beyond loopback now requires `required_token` to be
 * non-NULL (options.c refuses the combination that leaves it NULL before
 * this function is ever called), which is what stands in the bind
 * address's place once reaching the socket no longer implies a login on
 * this machine. `required_token`, if non-NULL, is the exact string every
 * request's `?token=` must equal -- not copied; must outlive `link`.
 *
 * Returns 0 on success, -1 on failure with a reason on stderr.
 */
int viewer_link_open(struct viewer_link *link, uint16_t port,
                     uint32_t bind_addr, const char *required_token);

/* Closes every client and the listening socket. */
void viewer_link_close(struct viewer_link *link);

/*
 * One pass: accept new connections, read whatever is available from each
 * client (completing a handshake, parsing subscribe lines, answering
 * pings, retiring a client that closed or violated the protocol), and
 * retry sending any client's still-pending stream slots. Never blocks
 * longer than `timeout_ms` even if nothing is ready.
 */
void viewer_link_poll(struct viewer_link *link, int timeout_ms);

/* Whether any page is subscribed to a stream, so a caller can skip the work
   behind one nobody is showing. */
int viewer_link_wanted(const struct viewer_link *link,
                       enum viewer_stream stream);

/*
 * The stream's message (viewer_message.h) to every client subscribed to it.
 * With none of them it makes nothing, and with nothing measured yet it sends
 * nothing. One longer than VIEWER_STREAM_MESSAGE_MAX is not sent, and that is
 * said once on stderr and in the debug log, and counted in `too_long`.
 *
 * **It queues, and does not send**, so calling it on every pass leaves
 * select() always ready and the loop never waits: viewer_stream.h has what
 * that cost, twice. The serve loop calls it for what `viewer_schedule_due()`
 * says is due, and `make bench-serve` is what measures it.
 */
void viewer_link_publish(struct viewer_link *link, enum viewer_stream stream,
                         const struct viewer_models *models);

/* One block's sound to every listener: `count` frames of left and right.
   Queued in order, never replaced. A change of tuning or rate drops what was
   waiting, so nothing of the last station is heard after it. */
void viewer_link_publish_fm_sound(struct viewer_link *link,
                                  const int16_t *frames, size_t count,
                                  double rate_hz, uint32_t tuning_generation,
                                  uint64_t now_ms);

/* How many clients are currently open -- for a status line, or a check. */
int viewer_link_client_count(const struct viewer_link *link);

/*
 * Wires ticket 06's inbound half to whatever can execute a command --
 * viewer_session.c, in production, via retune_receiver(). `ctx` is
 * handed back unchanged as `handler`'s first argument. Without a handler
 * set, a well-formed command is refused with a fixed reason rather than
 * silently doing nothing (see viewer_link.c's dispatch_command_line()).
 */
void viewer_link_set_command_handler(struct viewer_link *link,
                                     viewer_command_handler handler,
                                     void *ctx);

#endif
