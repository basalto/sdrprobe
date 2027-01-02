#include "server/json_writer.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

void json_begin(struct json_writer *w, char *out, size_t cap) {
    memset(w, 0, sizeof(*w));
    w->out = out;
    w->cap = cap;
}

static void put(struct json_writer *w, const char *text, size_t len) {
    if (w->full || len > w->cap - w->used) {
        w->full = 1;
        return;
    }
    memcpy(w->out + w->used, text, len);
    w->used += len;
}

/* What comes before any value: the comma, and its key. */
static void begin_value(struct json_writer *w, const char *key) {
    if (w->comma)
        put(w, ",", 1);
    w->comma = 1;
    if (key) {
        put(w, "\"", 1);
        put(w, key, strlen(key));
        put(w, "\":", 2);
    }
}

void json_open(struct json_writer *w, const char *key, char bracket) {
    begin_value(w, key);
    put(w, &bracket, 1);
    w->comma = 0;
}

void json_close(struct json_writer *w, char bracket) {
    put(w, &bracket, 1);
    w->comma = 1;
}

void json_value(struct json_writer *w, const char *key, const char *fmt, ...) {
    /* A double written with %.0f may have 309 digits. */
    char text[340];
    va_list args;
    int len;

    va_start(args, fmt);
    len = vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    begin_value(w, key);
    if (len <= 0 || (size_t)len >= sizeof(text))
        w->full = 1;
    else
        put(w, text, (size_t)len);
}

void json_bool(struct json_writer *w, const char *key, int value) {
    json_value(w, key, "%s", value ? "true" : "false");
}

void json_clipped(struct json_writer *w, const char *key, const char *text,
                  size_t len, size_t most) {
    size_t i, character = 0, spent = 0;
    size_t whole;       /* `used` before the character being written */

    begin_value(w, key);
    put(w, "\"", 1);
    whole = w->used;
    for (i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)text[i];
        const char *as = text + i;
        size_t as_len = 1;

        if ((ch & 0xC0) != 0x80) {
            whole = w->used;
            character = 0;
        }
        switch (ch) {
        case '"':  as = "\\\""; break;
        case '\\': as = "\\\\"; break;
        case '\n': as = "\\n";  break;
        case '\r': as = "\\r";  break;
        case '\t': as = "\\t";  break;
        default:
            if (ch < 0x20)
                as = "\\ufffd";
            break;
        }
        if (as != text + i)
            as_len = strlen(as);
        if (as_len > most - spent) {
            if (character)
                w->used = whole;
            break;
        }
        put(w, as, as_len);
        spent += as_len;
        character++;
    }
    put(w, "\"", 1);
}

void json_string(struct json_writer *w, const char *key, const char *text) {
    json_clipped(w, key, text ? text : "", text ? strlen(text) : 0, SIZE_MAX);
}

int json_keep(struct json_writer *w, const struct json_writer *before,
              size_t room) {
    if (!w->full && w->cap - w->used >= room)
        return 1;
    *w = *before;
    return 0;
}

size_t json_length(const struct json_writer *w) {
    return w->full ? 0 : w->used;
}
