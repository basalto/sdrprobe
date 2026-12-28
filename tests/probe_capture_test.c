/*
 * check-probe-capture -- the one loader every diagnostic in scripts/ reads a
 * capture through.
 *
 * The probes converted with a built-in 8-bit profile and never opened the
 * sidecar, so a 16-bit capture came back twice as long, as noise, under a
 * confident report (.scratch/device-model/issues/15-*). Nothing gates a
 * probe's output; what can be gated is that the samples reaching it are the
 * ones the capture holds.
 *
 * The fixtures are written here rather than taken from testfiles/, so this
 * runs with no external capture present.
 */

#include "check.h"

#include "probe_capture.h"

#define PAIRS 70000 /* past one internal chunk, so a seam between two is read */
#define DIR "build/"

static float a_i[PAIRS + 8], a_q[PAIRS + 8], a_m[PAIRS + 8];
static float b_i[PAIRS + 8], b_q[PAIRS + 8];

static unsigned char sample_byte(size_t n) {
    return (unsigned char)((n * 37 + n / 251) & 0xff);
}

static void write_text(const char *path, const char *text) {
    FILE *f = fopen(path, "w");
    check_true(path, f != NULL);
    if (!f)
        return;
    fputs(text, f);
    fclose(f);
}

/* The same signal twice: bytes, and those bytes as rescale_capture writes
   them, (byte - 127.5) * 16 in little-endian 16-bit. */
static void write_fixtures(void) {
    FILE *narrow = fopen(DIR "probe_u8.bin", "wb");
    FILE *wide = fopen(DIR "probe_s16.bin", "wb");
    size_t n;

    check_true("the fixtures open", narrow && wide);
    if (!narrow || !wide)
        exit(1);
    for (n = 0; n < 2 * PAIRS; n++) {
        int byte = sample_byte(n);
        int v = (2 * byte - 255) * 8;
        fputc(byte, narrow);
        fputc(v & 0xff, wide);
        fputc((v >> 8) & 0xff, wide);
    }
    fclose(narrow);
    fclose(wide);
    remove(DIR "probe_u8.json");
    write_text(DIR "probe_s16.json",
               "{ \"format\": \"signed 16-bit\", \"full_scale\": 2040.0, "
               "\"bytes_per_pair\": 4 }\n");
}

static size_t load(const char *path, struct device_profile *device, float *i,
                   float *q, float *m) {
    FILE *f = probe_capture_open(path, 2000000.0, device);
    size_t got;

    if (!f)
        return 0;
    got = probe_capture_read(f, device, i, q, m, PAIRS + 8);
    fclose(f);
    return got;
}

static void test_the_container_is_the_sidecars(void) {
    struct device_profile p;

    check_int("no sidecar is usable",
              probe_capture_profile(DIR "probe_u8.bin", 2e6, &p), 0);
    check_int("and is the house 8-bit", (int)p.bytes_per_pair, 2);
    check_close("at 127.5", p.full_scale, 127.5, 0.0);
    check_int("a 16-bit sidecar is usable",
              probe_capture_profile(DIR "probe_s16.bin", 2e6, &p), 0);
    check_int("and is four bytes a pair", (int)p.bytes_per_pair, 4);
    check_close("at the full scale it states", p.full_scale, 2040.0, 0.0);
}

static void test_both_containers_give_one_signal(void) {
    struct device_profile narrow, wide;
    size_t n, differ = 0, wrong = 0;

    check_size("8-bit pairs", load(DIR "probe_u8.bin", &narrow, a_i, a_q, a_m),
               PAIRS);
    check_size("16-bit pairs, not twice as many",
               load(DIR "probe_s16.bin", &wide, b_i, b_q, NULL), PAIRS);
    for (n = 0; n < PAIRS; n++)
        if (a_i[n] != (float)sample_byte(2 * n) - 127.5f ||
            a_q[n] != (float)sample_byte(2 * n + 1) - 127.5f ||
            a_m[n] != sqrtf(a_i[n] * a_i[n] + a_q[n] * a_q[n]))
            wrong++;
    check_size("samples and magnitudes in the device's counts", wrong, 0);

    probe_capture_normalise(&narrow, a_i, a_q, PAIRS);
    probe_capture_normalise(&wide, b_i, b_q, PAIRS);
    for (n = 0; n < PAIRS; n++)
        if (a_i[n] != b_i[n] || a_q[n] != b_q[n])
            differ++;
    check_size("over full scale the two are bit-identical", differ, 0);
}

/* The chain probes read block by block, and stop at a short one. */
static void test_a_read_carries_on_where_the_last_stopped(void) {
    struct device_profile p;
    FILE *f = fopen(DIR "probe_s16.bin", "rb");

    check_true("the fixture opens", f != NULL);
    if (!f || probe_capture_profile(DIR "probe_s16.bin", 2e6, &p) < 0)
        return;
    check_size("a first block", probe_capture_read(f, &p, b_i, b_q, NULL, 100),
               100);
    check_size("the rest", probe_capture_read(f, &p, b_i, b_q, NULL, PAIRS),
               PAIRS - 100);
    check_close("starting at pair 100", b_i[0],
                ((double)sample_byte(200) - 127.5) * 16.0, 0.0);
    check_size("then nothing", probe_capture_read(f, &p, b_i, b_q, NULL, 1), 0);
    fclose(f);
}

static void test_what_cannot_be_read_is_refused(void) {
    struct device_profile p;

    write_text(DIR "probe_silent.json", "{ \"format\": \"signed 16-bit\" }\n");
    check_int("16-bit with no full scale",
              probe_capture_profile(DIR "probe_silent.bin", 2e6, &p), -1);
    write_text(DIR "probe_cf32.json", "{ \"bytes_per_pair\": 8 }\n");
    check_int("a container the converter refuses",
              probe_capture_profile(DIR "probe_cf32.bin", 2e6, &p), -1);
    check_true("opening one", probe_capture_open(DIR "probe_cf32.bin", 2e6,
                                                  &p) == NULL);
    check_true("a file that is not there",
               probe_capture_open("no/such.bin", 2e6, &p) == NULL);
}

int main(void) {
    write_fixtures();
    test_the_container_is_the_sidecars();
    test_both_containers_give_one_signal();
    test_a_read_carries_on_where_the_last_stopped();
    test_what_cannot_be_read_is_refused();
    return check_report("the probes read the container a capture has");
}
