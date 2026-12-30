#define _GNU_SOURCE

#include "runtime/acquisition.h"
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/*
 * The handoff between the acquisition thread and the one that consumes blocks.
 *
 * This decides whether the program sees the signal at all, and it decides it
 * silently: a dropped block leaves no mark except a counter, and the counter
 * is the only thing telling an operator whether to believe what they are
 * looking at. It also has two modes now -- the overwriteable slot of ADR-0002,
 * and the lossless handoff scripted playback needs -- and the lossless one can
 * fail by hanging, which is the worst failure a check can have to catch.
 *
 * No receiver: publish_block does not know where its bytes came from. The file
 * worker is driven against a real capture, which is as close to the live path
 * as anything can get without hardware (ADR-0012, layer 1).
 */

static struct acquisition acq;
/* Sized for the widest container, so a test can hand publish_block a
   full-width block without the length outrunning the buffer. */
static unsigned char block[SAMPLE_BLOCK_BYTES_MAX];

static void fill(unsigned char value) {
    memset(block, value, sizeof(block));
}

static void setup(void) {
    memset(&acq, 0, sizeof(acq));
    check_int("acquisition_init succeeds", acquisition_init(&acq), 0);
}

static void teardown(void) {
    check_int("acquisition_destroy succeeds", acquisition_destroy(&acq), 0);
}

/* Take a block if there is one, and hand back the counters that came with
   it. */
static int take(struct slot_snapshot *snapshot) {
    return consume_latest(&acq, snapshot);
}

/*
 * The overwriteable slot: a consumer that falls behind loses blocks rather
 * than lagging, and always gets the newest one (ADR-0002).
 */
static void test_the_slot_overwrites(void) {
    struct slot_snapshot snap;

    setup();
    fill(0x11);
    publish_block(&acq, block, sizeof(block));
    fill(0x22);
    publish_block(&acq, block, sizeof(block));
    fill(0x33);
    publish_block(&acq, block, sizeof(block));

    check_int("three published, one waiting", take(&snap), 1);
    check_int("published counted", (long)snap.published_blocks, 3);
    check_int("processed counted", (long)snap.processed_blocks, 1);
    check_int("two were overwritten", (long)snap.overwritten_blocks, 2);
    /* Freshness over continuity: what survived is the newest block, not the
       oldest. A consumer that got 0x11 here would be showing stale data while
       claiming to be live. */
    check_int("and the survivor is the newest", acq.raw[0], 0x33);
    check_int("nothing left to take", take(&snap), 0);
    check_int("taking nothing does not count as processing",
              (long)snap.processed_blocks, 1);
    teardown();
}

/*
 * A block is consumed once. The generation is what enforces it, and without it
 * a slow producer would have the same block processed on every frame -- which
 * for a decoder means the same messages reported over and over.
 */
static void test_a_block_is_taken_once(void) {
    struct timespec after;
    struct slot_snapshot snap;

    setup();
    fill(0x44);
    publish_block(&acq, block, sizeof(block));
    check_int("the first take gets it", take(&snap), 1);
    check_int("the second does not", take(&snap), 0);
    check_int("nor the third", take(&snap), 0);
    check_int("processed once", (long)snap.processed_blocks, 1);
    clock_gettime(CLOCK_MONOTONIC, &after);
    check_true("stamped with this machine's clock",
               acq.raw_ended_at > 0.0 &&
                   acq.raw_ended_at <= (double)after.tv_sec +
                                           (double)after.tv_nsec / 1e9);

    fill(0x55);
    publish_block(&acq, block, sizeof(block));
    check_int("a new block is a new generation", take(&snap), 1);
    check_int("with the new contents", acq.raw[0], 0x55);
    teardown();
}

/* A dropped block still moves the stream on, and a retune breaks it. */
static void test_where_a_block_sits(void) {
    struct slot_snapshot snap;
    uint64_t first;

    setup();
    publish_block(&acq, block, sizeof(block));
    take(&snap);
    first = acq.raw_first_pair;
    publish_block(&acq, block, sizeof(block));
    publish_block(&acq, block, sizeof(block));
    publish_block(&acq, block, sizeof(block));
    take(&snap);
    check_int("two were dropped", (long)snap.overwritten_blocks, 2);
    check_size("and are counted", (size_t)(acq.raw_first_pair - first),
               3 * sizeof(block) / 2);
    first = acq.raw_first_pair;
    acquisition_wait_out(&acq, 0.0);
    publish_block(&acq, block, sizeof(block));
    take(&snap);
    check_true("a retune is a break",
               acq.raw_first_pair - first >= ACQUISITION_BREAK_PAIRS);
    check_size("the stream is at the block's end",
               (size_t)acquisition_stream_position(&acq),
               (size_t)acq.raw_first_pair + sizeof(block) / 2);

    receiver_callback(&acq, block, sizeof(block));
    take(&snap);
    first = acq.raw_first_pair;
    receiver_callback(&acq, NULL, 0);
    check_int("samples lost are no block", take(&snap), 0);
    check_int("nor a malformed one", (long)snap.malformed_blocks, 0);
    receiver_callback(&acq, block, sizeof(block));
    take(&snap);
    check_true("and what follows them does not follow on",
               acq.raw_first_pair - first >= ACQUISITION_BREAK_PAIRS);
    teardown();
}

/* Blocks that are not a whole number of I/Q pairs, or not a block at all. */
static void test_malformed_blocks(void) {
    struct slot_snapshot snap;

    setup();
    publish_block(&acq, block, 0);
    check_int("an empty block publishes nothing", take(&snap), 0);
    check_int("and is counted malformed", (long)snap.malformed_blocks, 1);

    /* Oversized is measured against the *buffer*, which holds a block at the
       widest container acquisition carries -- SAMPLE_BLOCK_PAIRS pairs at
       SAMPLE_MAX_BYTES_PER_PAIR bytes each. It is not SAMPLE_BLOCK_BYTES,
       which is only the 8-bit case (ticket 09). */
    publish_block(&acq, block, SAMPLE_BLOCK_BYTES_MAX + 2);
    check_int("an oversized block publishes nothing", take(&snap), 0);
    check_int("and is counted too", (long)snap.malformed_blocks, 2);
    check_int("a full-width block is not oversized",
              (long)SAMPLE_BLOCK_BYTES_MAX,
              (long)SAMPLE_BLOCK_PAIRS * SAMPLE_MAX_BYTES_PER_PAIR);

    /* An odd length is half an I/Q pair. The pair is dropped and the rest is
       kept: a truncated block is still signal, and refusing it entirely would
       throw away 65 ms because of one byte. */
    fill(0x66);
    publish_block(&acq, block, 1001);
    check_int("an odd length still publishes", take(&snap), 1);
    check_int("truncated to whole pairs", (long)acq.raw_len, 1000);
    check_int("and counted malformed", (long)snap.malformed_blocks, 3);

    /* A single byte is a pair once truncated -- of nothing. It must not
       publish an empty block. */
    publish_block(&acq, block, 1);
    check_int("one byte publishes nothing", take(&snap), 0);
    teardown();
}

/* Publishing after a stop is a no-op: the consumer is gone. */
static void test_stop_closes_the_slot(void) {
    struct slot_snapshot snap;

    setup();
    request_worker_stop(&acq);
    check_int("the stop is visible to a worker", worker_stop_requested(&acq),
              1);
    fill(0x77);
    publish_block(&acq, block, sizeof(block));
    check_int("nothing was published", take(&snap), 0);
    check_int("and nothing counted", (long)snap.published_blocks, 0);
    teardown();
}

/* ---- the lossless handoff ------------------------------------------- */

struct publisher {
    int count;
    int published;
    unsigned char first_value;
};

static void *publish_many(void *arg) {
    struct publisher *p = arg;
    unsigned char local[SAMPLE_BLOCK_BYTES];

    for (int i = 0; i < p->count; i++) {
        memset(local, (unsigned char)(p->first_value + i), sizeof(local));
        publish_block(&acq, local, sizeof(local));
        p->published++;
    }
    return NULL;
}

/*
 * With the lossless handoff the publisher waits instead of overwriting, so a
 * consumer sees every block in order however slowly it gets round to them.
 * This is what makes a scripted decode repeatable; without it the same capture
 * decoded 6 Mode S frames on an idle machine and 1 on a busy one.
 */
static void test_lossless_delivers_every_block(void) {
    struct publisher p = { 16, 0, 1 };
    struct slot_snapshot snap;
    pthread_t thread;
    int seen = 0;
    int out_of_order = 0;
    int guard = 0;

    setup();
    acquisition_set_lossless(&acq, 1);
    check_int("the publisher starts", pthread_create(&thread, NULL,
                                                     publish_many, &p),
              0);
    while (seen < p.count && guard++ < 100000) {
        if (!take(&snap)) {
            struct timespec pause = { 0, 200000L };
            nanosleep(&pause, NULL);
            continue;
        }
        if (acq.raw[0] != (unsigned char)(1 + seen))
            out_of_order++;
        seen++;
    }
    pthread_join(thread, NULL);
    take(&snap);

    check_int("every block published", p.published, p.count);
    check_int("every block consumed", seen, p.count);
    check_int("in the order they were published", out_of_order, 0);
    /* The whole point: nothing was dropped. */
    check_int("nothing overwritten", (long)snap.overwritten_blocks, 0);
    check_int("published equals processed",
              (long)snap.published_blocks, (long)snap.processed_blocks);
    teardown();
}

static void *publish_one(void *arg) {
    unsigned char local[SAMPLE_BLOCK_BYTES];

    (void)arg;
    memset(local, 0x99, sizeof(local));
    publish_block(&acq, local, sizeof(local));
    return NULL;
}

/*
 * A lossless publisher waiting for a consumer that never comes back must be
 * woken by the stop, or the join in stop_acquisition() never returns and the
 * program hangs on exit with no message.
 *
 * This check has to bound its own wait: a failure here is a hang, and a hung
 * check is worse than a failing one.
 */
static void test_stop_wakes_a_waiting_publisher(void) {
    struct slot_snapshot snap;
    pthread_t thread;
    struct timespec deadline;

    setup();
    acquisition_set_lossless(&acq, 1);
    /* Fill the slot so the publisher below has to wait. */
    fill(0x88);
    publish_block(&acq, block, sizeof(block));

    check_int("the publisher starts",
              pthread_create(&thread, NULL, publish_one, NULL), 0);
    /* Give it time to reach the wait rather than racing past it. */
    struct timespec settle = { 0, 50000000L };
    nanosleep(&settle, NULL);
    check_int("it is indeed waiting -- the slot is still full",
              (long)acq.latest.published_blocks, 1);

    request_worker_stop(&acq);
    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_sec += 5;
    if (pthread_timedjoin_np(thread, NULL, &deadline) != 0) {
        check_msg(0, "the publisher did not wake: request_worker_stop must "
                     "broadcast, or shutdown hangs on the join\n");
        /* It is still blocked on the condition; joining it later is not
           possible and the process must not hang. */
        check_report("acquisition slot");
        fflush(stdout);
        fflush(stderr);
        _exit(1);
    }
    take(&snap);
    teardown();
}

/* ---- the file worker ------------------------------------------------- */

/*
 * The paced file worker, driven against a real capture with the lossless
 * handoff on: every byte of the file must arrive exactly once, in order, and
 * the worker must report a clean end rather than an error.
 *
 * This is the path `--file ... headless --decode --once` takes, and the
 * reason a capture decodes the same messages every run.
 */
static void test_file_worker_reads_a_capture_whole(void) {
    const char *path = "testfiles/adsb_cpr_pair.bin";
    FILE *capture = fopen(path, "rb");
    struct slot_snapshot snap;
    pthread_t thread;
    uint64_t bytes = 0;
    long size;
    int guard = 0;

    if (!capture) {
        check_skip(path);
        return;
    }
    fseek(capture, 0, SEEK_END);
    size = ftell(capture);
    fseek(capture, 0, SEEK_SET);

    setup();
    acq.capture_bytes = (uint64_t)size;
    acquisition_set_lossless(&acq, 1);
    acquisition_attach_source(&acq, NULL, capture, 2000000U, 2, path, 0);
    check_int("the file worker starts",
              pthread_create(&thread, NULL, file_worker, &acq), 0);

    memset(&snap, 0, sizeof(snap));
    while (!snap.worker_done && guard++ < 1000000) {
        if (take(&snap))
            bytes += acq.raw_len;
        else {
            struct timespec pause = { 0, 200000L };
            nanosleep(&pause, NULL);
        }
    }
    pthread_join(thread, NULL);
    while (take(&snap))
        bytes += acq.raw_len;

    check_int("the worker finished", snap.worker_done, 1);
    check_msg(!snap.worker_failed, "the worker failed: %s\n",
              snap.worker_error);
    /* Every byte, once. A short count means blocks were dropped; a long one
       means the capture was replayed. */
    check_int("every byte of the capture arrived", (long)bytes, size);
    check_int("nothing was overwritten", (long)snap.overwritten_blocks, 0);
    check_int("and nothing was malformed", (long)snap.malformed_blocks, 0);
    check_close("the last block ends where the recording does",
                acq.raw_ended_at, (double)size / 2.0 / 2000000.0, 1e-9);
    fclose(capture);
    teardown();
}

/* Going round again is a jump back, and said so: a place in the recording is
   what the block's time is. */
static void test_a_loop_goes_back(void) {
    const char *path = "testfiles/adsb_cpr_pair.bin";
    FILE *capture = fopen(path, "rb");
    struct slot_snapshot snap;
    pthread_t thread;
    double last = 0.0, length;
    uint64_t last_pair = 0;
    int guard = 0, back = 0;

    if (!capture) {
        check_skip(path);
        return;
    }
    setup();
    fseek(capture, 0, SEEK_END);
    acq.capture_bytes = (uint64_t)ftell(capture);
    fseek(capture, 0, SEEK_SET);
    length = (double)acq.capture_bytes / 2.0 / 2000000.0;
    acquisition_set_lossless(&acq, 1);
    acquisition_attach_source(&acq, NULL, capture, 2000000U, 2, path, 1);
    pthread_create(&thread, NULL, file_worker, &acq);
    while (!back && guard++ < 1000000) {
        struct timespec pause = { 0, 200000L };

        if (!take(&snap)) {
            nanosleep(&pause, NULL);
            continue;
        }
        check_true("never past the end", acq.raw_ended_at <= length + 1e-9);
        back = acq.raw_ended_at < last;
        if (last_pair)
            check_int("the stream breaks where it goes round, and only there",
                      acq.raw_first_pair - last_pair >= ACQUISITION_BREAK_PAIRS,
                      back);
        last_pair = acq.raw_first_pair;
        last = acq.raw_ended_at;
    }
    check_int("it went back", back, 1);
    request_worker_stop(&acq);
    pthread_join(thread, NULL);
    fclose(capture);
    teardown();
}

/*
 * A block is SAMPLE_BLOCK_PAIRS pairs, so how many *bytes* that is depends on
 * the source's container -- and a container wider than the buffers is refused
 * rather than overrunning them (ticket 09).
 */
static void test_block_bytes_follow_the_container(void) {
    setup();

    check_int("8-bit attaches", acquisition_attach_source(&acq, NULL, NULL,
                                                          2000000U, 2, NULL, 0),
              0);
    check_size("and a block is 262144 bytes", acquisition_block_bytes(&acq),
               (size_t)SAMPLE_BLOCK_PAIRS * 2);

    check_int("16-bit attaches", acquisition_attach_source(&acq, NULL, NULL,
                                                           2000000U, 4, NULL, 0),
              0);
    check_size("and the same block is 524288", acquisition_block_bytes(&acq),
               (size_t)SAMPLE_BLOCK_PAIRS * 4);
    check_size("which is what the buffers hold",
               (size_t)SAMPLE_BLOCK_BYTES_MAX,
               (size_t)SAMPLE_BLOCK_PAIRS * SAMPLE_MAX_BYTES_PER_PAIR);

    /* Wider than the buffers: refused, not truncated and not overrun. The
       refusal explains itself on stderr, which is right for a user and noise
       in a report, so it is muted for the one call that provokes it -- the
       return value is what is under test, not the wording. */
    {
        int saved = dup(STDERR_FILENO);
        int null_fd = open("/dev/null", O_WRONLY);
        if (null_fd >= 0) {
            dup2(null_fd, STDERR_FILENO);
            close(null_fd);
        }
        int refused = acquisition_attach_source(&acq, NULL, NULL, 2000000U, 8,
                                                NULL, 0);
        fflush(stderr);
        if (saved >= 0) {
            dup2(saved, STDERR_FILENO);
            close(saved);
        }
        check_int("a container too wide is refused", refused, -1);
    }
    check_int("a null acquisition too",
              acquisition_attach_source(NULL, NULL, NULL, 2000000U, 2, NULL, 0),
              -1);

    /* Zero means "unstated", which is the house convention. */
    check_int("zero attaches", acquisition_attach_source(&acq, NULL, NULL,
                                                         2000000U, 0, NULL, 0),
              0);
    check_size("as two bytes a pair", acquisition_block_bytes(&acq),
               (size_t)SAMPLE_BLOCK_PAIRS * 2);
}

/* A disk that fills has to be told from a recording that finished. */
static void test_a_recording_says_how_it_went(void) {
    struct acquisition_record_request req = {
        .frequency_hz = 948400000, .sample_rate = 2000000,
        .seconds = 0.05, .format = SAMPLE_FORMAT_U8, .full_scale = 127.5f
    };
    struct acquisition_recording r;

    setup();
    acquisition_recording_report(&acq, &r);
    check_str("none yet", r.path, "");
    fill(0x7f);
    check_int("starts", acquisition_start_recording(&acq,
              "build/acquisition_record.bin", &req), 0);
    acquisition_recording_report(&acq, &r);
    check_int("is under way", r.active, 1);
    publish_block(&acq, block, acquisition_block_bytes(&acq));
    acquisition_recording_report(&acq, &r);
    check_int("finishes", r.active, 0);
    check_str("with nothing wrong", r.error, "");
    check_close("and its length", r.seconds, 0.0655, 0.0005);
    if (access("/dev/full", W_OK) == 0) {
        check_int("starts again",
                  acquisition_start_recording(&acq, "/dev/full", &req), 0);
        publish_block(&acq, block, acquisition_block_bytes(&acq));
        acquisition_recording_report(&acq, &r);
        check_int("ends", r.active, 0);
        check_true("and says it is short",
                   strstr(r.error, "stopped short") != NULL);
    }
    unlink("build/acquisition_record.bin");
    unlink("build/acquisition_record.bin.json");
    unlink("build/acquisition_record.json");
    teardown();
}

/* A retune ends a recording: the file stops there and the report says why. */
static void test_a_recording_cut_short_says_why(void) {
    struct acquisition_record_request req = {
        .frequency_hz = 434000000, .sample_rate = 2000000,
        .seconds = 30.0, .format = SAMPLE_FORMAT_U8, .full_scale = 127.5f
    };
    struct acquisition_recording r;
    struct stat st;

    setup();
    acquisition_recording_report(&acq, &r);
    acquisition_stop_recording(&acq, "the receiver was retuned");
    acquisition_recording_report(&acq, &r);
    check_str("ending nothing is not an error", r.error, "");

    fill(0x7f);
    check_int("starts", acquisition_start_recording(&acq,
              "build/acquisition_cut.bin", &req), 0);
    publish_block(&acq, block, acquisition_block_bytes(&acq));
    acquisition_recording_report(&acq, &r);
    acquisition_stop_recording(&acq, "the receiver was retuned");
    publish_block(&acq, block, acquisition_block_bytes(&acq));
    acquisition_recording_report(&acq, &r);
    check_int("ended", r.active, 0);
    check_str("and why", r.error, "stopped early: the receiver was retuned");
    check_close("its length is what was kept", r.seconds, 0.0655, 0.0005);
    check_int("the file is there", stat("build/acquisition_cut.bin", &st), 0);
    check_size("without the block that came after", (size_t)st.st_size,
               acquisition_block_bytes(&acq));

    check_int("the next one starts", acquisition_start_recording(&acq,
              "build/acquisition_cut.bin", &req), 0);
    acquisition_stop_recording(&acq, NULL);
    acquisition_recording_report(&acq, &r);
    check_str("and does not inherit the reason", r.error, "");

    check_int("one with a gap", acquisition_start_recording(&acq,
              "build/acquisition_cut.bin", &req), 0);
    publish_block(&acq, block, 1024);
    acquisition_refuse_recording(&acq, "busy");
    acquisition_stop_recording(&acq, "the receiver settings were changed");
    acquisition_recording_report(&acq, &r);
    check_str("says both", r.error, "stopped early: the receiver settings "
              "were changed; 1 block(s) arrived short");

    acquisition_refuse_recording(&acq, "busy");
    acquisition_recording_report(&acq, &r);
    check_str("a refusal says why", r.error, "busy");
    unlink("build/acquisition_cut.bin");
    unlink("build/acquisition_cut.bin.json");
    unlink("build/acquisition_cut.json");
    teardown();
}

/*
 * The block being filled when a live receiver is retuned straddles it, and the
 * tuner takes its settle after that. None of it may open a recording or the
 * samples kept for the signal menu; what is on screen is not held up.
 */
static void test_a_retune_is_waited_out(void) {
    struct acquisition_record_request req = {
        .frequency_hz = 948400000, .sample_rate = 2000000,
        .seconds = 0.05, .format = SAMPLE_FORMAT_U8, .full_scale = 127.5f
    };
    struct acquisition_recording r;
    struct slot_snapshot snap;
    unsigned char first = 0;
    FILE *f;
    int i;

    setup();
    acq.sample_rate = 2000000;
    check_int("the ring opens", iq_ring_init(&acq.ring, 1.0), 0);
    check_int("and is configured",
              iq_ring_configure(&acq.ring, 2000000, SAMPLE_FORMAT_U8, 127.5f,
                                948400000, 0, GAIN_UNIT_TENTHS_DB, 0, 0.0,
                                "a check", "none"), 0);
    acquisition_wait_out(&acq, 0.10);
    check_int("a recording starts at once", acquisition_start_recording(&acq,
              "build/acquisition_settle.bin", &req), 0);
    /* 0.10 s at 2 MS/s is 200000 pairs, and one block more for the one that
       was being filled: three blocks of 131072. */
    for (i = 1; i <= 3; i++) {
        fill((unsigned char)i);
        publish_block(&acq, block, acquisition_block_bytes(&acq));
        check_int("the screen still gets it", take(&snap), 1);
    }
    acquisition_recording_report(&acq, &r);
    check_int("and is still waiting", r.active, 1);
    check_close("with nothing written", r.seconds, 0.0, 1e-9);
    check_close("nor kept", iq_ring_available_seconds(&acq.ring), 0.0, 1e-9);
    fill(4);
    publish_block(&acq, block, acquisition_block_bytes(&acq));
    acquisition_recording_report(&acq, &r);
    check_int("the next block is the recording", r.active, 0);
    check_str("and nothing is wrong with it", r.error, "");
    check_close("whole", r.seconds, 0.0655, 0.0005);
    f = fopen("build/acquisition_settle.bin", "rb");
    check_true("the file opens", f != NULL);
    if (f) {
        check_size("and has a first byte", fread(&first, 1, 1, f), 1);
        fclose(f);
    }
    check_int("of the new tuning", first, 4);
    check_close("the ring starts there too",
                iq_ring_available_seconds(&acq.ring), 0.0655, 0.0005);

    iq_ring_free(&acq.ring);
    unlink("build/acquisition_settle.bin");
    unlink("build/acquisition_settle.json");
    teardown();
}

int main(void) {
    test_a_retune_is_waited_out();
    test_a_recording_cut_short_says_why();
    test_a_recording_says_how_it_went();
    test_block_bytes_follow_the_container();
    test_the_slot_overwrites();
    test_a_block_is_taken_once();
    test_where_a_block_sits();
    test_malformed_blocks();
    test_stop_closes_the_slot();
    test_lossless_delivers_every_block();
    test_stop_wakes_a_waiting_publisher();
    test_file_worker_reads_a_capture_whole();
    test_a_loop_goes_back();

    return check_report("acquisition slot");
}
