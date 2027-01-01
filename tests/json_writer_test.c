#include "check.h"

#include "server/json_writer.h"

/*
 * The writer every JSON message of the Viewer link goes through. What matters
 * most is the end of the buffer: every size from nothing to enough is tried,
 * with a guard behind it.
 */

static void an_object(struct json_writer *w) {
    json_open(w, NULL, '{');
    json_string(w, "name", "a \"b\"\n");
    json_value(w, "hz", "%.0f", 948400000.0);
    json_bool(w, "live", 1);
    json_open(w, "rows", '[');
    json_open(w, NULL, '{');
    json_value(w, "n", "%d", 1);
    json_close(w, '}');
    json_value(w, NULL, "%d", 2);
    json_string(w, NULL, NULL);
    json_close(w, ']');
    json_open(w, "none", '[');
    json_close(w, ']');
    json_value(w, "last", "null");
    json_close(w, '}');
}

static const char expected[] =
    "{\"name\":\"a \\\"b\\\"\\n\",\"hz\":948400000,\"live\":true,"
    "\"rows\":[{\"n\":1},2,\"\"],\"none\":[],\"last\":null}";

static void test_commas_and_keys(void) {
    struct json_writer w;
    char out[256] = "";

    json_begin(&w, out, sizeof(out));
    an_object(&w);
    check_size("the whole of it", json_length(&w), sizeof(expected) - 1);
    out[json_length(&w)] = '\0';
    check_str("with its commas where they belong", out, expected);
}

static void test_it_never_writes_past_the_end(void) {
    size_t need = sizeof(expected) - 1, cap, i;

    for (cap = 0; cap <= need; cap++) {
        struct json_writer w;
        char out[sizeof(expected) + 16];
        int touched = 0;

        memset(out, '#', sizeof(out));
        json_begin(&w, out, cap);
        an_object(&w);
        for (i = cap; i < sizeof(out); i++)
            touched |= out[i] != '#';
        check_msg(!touched, "%zu bytes: nothing after them is written\n", cap);
        check_msg(json_length(&w) == (cap == need ? need : 0),
                  "%zu bytes of %zu: length %zu\n", cap, need,
                  json_length(&w));
    }
}

/* Once something did not fit, what comes after it is not written either, even
   if it would: half an object with its end on is still half an object. */
static void test_what_does_not_fit_is_remembered(void) {
    struct json_writer w;
    char out[16];

    json_begin(&w, out, sizeof(out));
    json_open(&w, NULL, '[');
    json_string(&w, NULL, "longer than the buffer");
    json_value(&w, NULL, "%d", 1);
    json_close(&w, ']');
    check_size("no length", json_length(&w), 0);
}

static void test_a_list_stops_at_a_whole_row(void) {
    struct json_writer w;
    char out[40];
    int i;

    json_begin(&w, out, sizeof(out));
    json_open(&w, NULL, '[');
    for (i = 0; i < 100; i++) {
        struct json_writer before = w;

        json_open(&w, NULL, '{');
        json_value(&w, "n", "%d", i);
        json_close(&w, '}');
        if (!json_keep(&w, &before, 1))
            break;
    }
    json_close(&w, ']');
    check_int("four rows of eight and the brackets", i, 4);
    out[json_length(&w)] = '\0';
    check_str("and the list closes", out,
              "[{\"n\":0},{\"n\":1},{\"n\":2},{\"n\":3}]");
}

static void test_escapes(void) {
    struct json_writer w;
    char out[64];

    json_begin(&w, out, sizeof(out));
    json_string(&w, NULL, "\\ \t \r \x01 \xc3\xa9");
    out[json_length(&w)] = '\0';
    check_str("what JSON may not hold as it is", out,
              "\"\\\\ \\t \\r \\ufffd \xc3\xa9\"");
}

static const char *clipped(const char *text, size_t most) {
    static char out[64];
    struct json_writer w;

    json_begin(&w, out, sizeof(out));
    json_clipped(&w, NULL, text, strlen(text), most);
    out[json_length(&w)] = '\0';
    return out;
}

static void test_a_clip_cuts_between_characters(void) {
    check_str("plain text at its length", clipped("abcd", 4), "\"abcd\"");
    check_str("and short of it", clipped("abcd", 3), "\"abc\"");
    check_str("an escape goes whole", clipped("ab\"", 3), "\"ab\"");
    check_str("and fits whole", clipped("ab\"", 4), "\"ab\\\"\"");
    check_str("two bytes of one character, or none",
              clipped("ab\xc3\xa9", 3), "\"ab\"");
    check_str("and both when they fit", clipped("ab\xc3\xa9", 4),
              "\"ab\xc3\xa9\"");
    check_str("four of them", clipped("a\xf0\x9f\x93\xa1", 4), "\"a\"");
}

int main(void) {
    test_commas_and_keys();
    test_it_never_writes_past_the_end();
    test_what_does_not_fit_is_remembered();
    test_a_list_stops_at_a_whole_row();
    test_escapes();
    test_a_clip_cuts_between_characters();
    return check_report("JSON into a buffer of fixed size, and its end");
}
