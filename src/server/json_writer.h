#ifndef JSON_WRITER_H
#define JSON_WRITER_H

#include <stddef.h>

/*
 * JSON into a buffer of fixed size: the commas, the escaping and the limit.
 *
 * Nothing is ever written past the end, and once something has not fitted
 * nothing more is written until json_keep() cuts it off again. A caller writes
 * the whole message without looking and asks json_length() at the end.
 *
 * Every string goes through json_string(), also one this program wrote: which
 * ones could hold a quote is not a thing to remember at each call.
 *
 * `key` is NULL inside an array and for the message itself.
 */
struct json_writer {
    char *out;
    size_t cap;
    size_t used;
    int comma;      /* whether the next value needs one before it */
    int full;       /* something did not fit */
};

void json_begin(struct json_writer *w, char *out, size_t cap);

/* `bracket` is '{' or '[', and the same one's other half to close. */
void json_open(struct json_writer *w, const char *key, char bracket);
void json_close(struct json_writer *w, char bracket);

/* A number, or a literal such as `null`. */
void json_value(struct json_writer *w, const char *key, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
void json_bool(struct json_writer *w, const char *key, int value);
/* NULL is the empty string. */
void json_string(struct json_writer *w, const char *key, const char *text);
/* `len` bytes of `text`, cut to `most` bytes of output and never inside a
   character: a browser closes the connection over a broken one. */
void json_clipped(struct json_writer *w, const char *key, const char *text,
                  size_t len, size_t most);

/*
 * A list that may not fit, one row at a time:
 *
 *     struct json_writer row = w;
 *     ... write the row to w ...
 *     if (!json_keep(&w, &row, room))
 *         break;
 *
 * The row stays when it fitted and left `room` bytes for what follows the
 * list. Otherwise it is taken out whole, and the list ends there.
 */
int json_keep(struct json_writer *w, const struct json_writer *before,
              size_t room);

/* The length of what was written, or 0 when it did not all fit: half an object
   is not JSON. */
size_t json_length(const struct json_writer *w);

#endif
