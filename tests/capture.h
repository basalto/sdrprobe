#ifndef TESTS_CAPTURE_H
#define TESTS_CAPTURE_H

/*
 * A recording, as a suite reads it: block by block in the program's own
 * floats, and a walk over one made once for every test that asks about it.
 *
 *     struct capture c;
 *
 *     if (!capture_open(&c, path, RATE))
 *         return 0;
 *     while ((pairs = capture_block(&c, I, Q, M, BLOCK_PAIRS)))
 *         ...
 *
 * The container comes from the sidecar. Whole blocks only, so a walk repeats.
 */

#include "check.h"
#include "probe_capture.h"

struct capture {
    FILE *file;
    struct device_profile device;
};

/* 0 when the recording is not here, having reported the skip. */
static inline int capture_open(struct capture *c, const char *path,
                               double rate_hz) {
    FILE *there = fopen(path, "rb");

    c->file = NULL;
    if (!there) {
        check_skip(path);
        return 0;
    }
    fclose(there);
    c->file = probe_capture_open(path, rate_hz, &c->device);
    check_msg(c->file != NULL, "%s cannot be read\n", path);
    return c->file != NULL;
}

static inline void capture_close(struct capture *c) {
    if (c->file)
        fclose(c->file);
    c->file = NULL;
}

/* `pairs`, or 0 once less than that is left, and then it is closed. */
static inline size_t capture_block(struct capture *c, float *i, float *q,
                                   float *magnitude, size_t pairs) {
    if (c->file && probe_capture_read(c->file, &c->device, i, q, magnitude,
                                      pairs) == pairs)
        return pairs;
    capture_close(c);
    return 0;
}

/*
 * What a walk came to, kept for the next test that wants the same one. `key` is
 * everything the walk depends on, globals included, in a struct cleared
 * with memset() first. A test that is about doing it twice must not ask here.
 */
struct capture_kept {
    struct capture_kept *next;
    void *key, *walk;
    size_t key_size, walk_size;
};
static struct capture_kept *capture_walks;

static inline int capture_recall(const void *key, size_t key_size, void *walk,
                                 size_t walk_size) {
    const struct capture_kept *k;

    for (k = capture_walks; k; k = k->next)
        if (k->key_size == key_size && k->walk_size == walk_size &&
            memcmp(k->key, key, key_size) == 0) {
            memcpy(walk, k->walk, walk_size);
            return 1;
        }
    return 0;
}

static inline void capture_keep(const void *key, size_t key_size,
                                const void *walk, size_t walk_size) {
    struct capture_kept *k = malloc(sizeof(*k));

    if (!k || !(k->key = malloc(key_size)) || !(k->walk = malloc(walk_size))) {
        fprintf(stderr, "no memory to keep a walk\n");
        exit(2);
    }
    memcpy(k->key, key, key_size);
    memcpy(k->walk, walk, walk_size);
    k->key_size = key_size;
    k->walk_size = walk_size;
    k->next = capture_walks;
    capture_walks = k;
}

#endif /* TESTS_CAPTURE_H */
