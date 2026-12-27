/*
 * Deterministic checks for retrospective signal analysis.
 *
 *   make check-signal-analysis
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "core/device_profile.h"
#include "core/sdr_dsp.h"
#include "runtime/signal_analysis.h"

static int load_capture(const char *path, float **i_out, float **q_out, size_t *pairs_out) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    rewind(f);

    struct device_profile dev = device_profile_rtlsdr("probe", DEVICE_TUNER_R820T, NULL, 0);
    size_t pairs = (size_t)sz / dev.bytes_per_pair;
    if (pairs > 131072 * 2) pairs = 131072 * 2; /* 2 blocks */

    unsigned char *raw = malloc(pairs * dev.bytes_per_pair);
    float *i_buf = malloc(pairs * sizeof(float));
    float *q_buf = malloc(pairs * sizeof(float));
    float *mag_buf = malloc(pairs * sizeof(float));

    if (!raw || !i_buf || !q_buf || !mag_buf || fread(raw, dev.bytes_per_pair, pairs, f) != pairs) {
        fclose(f);
        free(raw); free(i_buf); free(q_buf); free(mag_buf);
        return 0;
    }
    fclose(f);

    sdr_dsp_convert_iq(&dev, raw, pairs * dev.bytes_per_pair, i_buf, q_buf, mag_buf, pairs);
    free(raw);
    free(mag_buf);

    *i_out = i_buf;
    *q_out = q_buf;
    *pairs_out = pairs;
    return 1;
}

static void test_bare_carrier_analysis(void) {
    float *i_s, *q_s;
    size_t pairs;
    if (!load_capture("testfiles/carrier_75000_bare.bin", &i_s, &q_s, &pairs)) {
        check_skip("testfiles/carrier_75000_bare.bin is missing");
        return;
    }

    struct signal_analysis_result res;
    /* The 75 MHz harmonic was recorded tuned 300 kHz below carrier (carrier is at +300 kHz) */
    int rc = signal_analysis_run(i_s, q_s, pairs, 2000000.0, 300000.0, 127.5f, NULL, &res);
    check_int("bare carrier analysis returns 0", rc, 0);
    check_int("carrier found", res.carrier_found, 1);
    check_str("verdict summary is Bare carrier", res.verdict_summary, "Bare carrier");
    check_true("standing fraction is >= 0.80", res.carrier_power_fraction >= 0.80);
    check_int("no technology evidence claimed when hint is NULL", res.has_technology_evidence, 0);

    free(i_s);
    free(q_s);
}

static void test_modulated_carrier_analysis(void) {
    float *i_s, *q_s;
    size_t pairs;
    if (!load_capture("testfiles/gsm_arfcn_69.bin", &i_s, &q_s, &pairs)) {
        check_skip("testfiles/gsm_arfcn_69.bin is missing");
        return;
    }

    struct signal_analysis_result res;
    /* GSM capture is tuned 400 kHz below carrier */
    int rc = signal_analysis_run(i_s, q_s, pairs, 2000000.0, 400000.0, 127.5f, "gsm", &res);
    check_int("modulated carrier analysis returns 0", rc, 0);
    check_int("carrier found", res.carrier_found, 1);
    check_str("verdict summary is Modulated carrier", res.verdict_summary, "Modulated carrier");
    check_true("standing fraction is < 0.80", res.carrier_power_fraction < 0.80);

    free(i_s);
    free(q_s);
}

static void test_pulsed_signal_analysis(void) {
    float *i_s, *q_s;
    size_t pairs;
    if (!load_capture("testfiles/adsb_cpr_pair.bin", &i_s, &q_s, &pairs)) {
        check_skip("testfiles/adsb_cpr_pair.bin is missing");
        return;
    }

    struct signal_analysis_result res;
    int rc = signal_analysis_run(i_s, q_s, pairs, 2000000.0, 0.0, 127.5f, NULL, &res);
    check_int("pulsed signal analysis returns 0", rc, 0);
    check_str("verdict summary is No standing carrier",
              res.verdict_summary, "No standing carrier");
    check_true("standing fraction is < 0.35", res.carrier_power_fraction < 0.35);

    free(i_s);
    free(q_s);
}

static void test_refusals_and_invalid_inputs(void) {
    struct signal_analysis_result res;
    check_int("NULL samples refused", signal_analysis_run(NULL, NULL, 10000, 2e6, 0.0, 127.5f, NULL, &res), -1);
    float dummy[100];
    check_int("short buffer refused", signal_analysis_run(dummy, dummy, 500, 2e6, 0.0, 127.5f, NULL, &res), -1);
    check_int("NULL result refused", signal_analysis_run(dummy, dummy, 10000, 2e6, 0.0, 127.5f, NULL, NULL), -1);
}

/*
 * One stretch of a capture, through the ring the way the program keeps it, and
 * out as a report. `wide` puts the same signal in a 16-bit container first:
 * (byte - 127.5) * 16, full scale 2040, as scripts/rescale_capture.c does.
 */
#define REPORT_PAIRS 1000000  /* half a second at 2 MS/s */

static int report_through_ring(const char *path, uint32_t rate,
                               double offset_hz, const char *technology,
                               int wide, struct signal_analysis_result *out) {
    static unsigned char narrow[2 * REPORT_PAIRS], wider[4 * REPORT_PAIRS];
    const uint32_t tuned_hz = 433900000;
    struct iq_ring ring;
    struct iq_snapshot *snap;
    size_t got, n;
    int rc;
    FILE *f = fopen(path, "rb");

    if (!f)
        return 1;
    got = fread(narrow, 1, sizeof(narrow), f) & ~(size_t)1;
    fclose(f);
    for (n = 0; n < got; n++) {
        uint16_t raw = (uint16_t)(int16_t)((2 * (int)narrow[n] - 255) * 8);
        wider[2 * n] = (unsigned char)(raw & 0xFF);
        wider[2 * n + 1] = (unsigned char)(raw >> 8);
    }

    iq_ring_init(&ring, 2.0);
    iq_ring_configure(&ring, rate,
                      wide ? SAMPLE_FORMAT_S16 : SAMPLE_FORMAT_U8,
                      wide ? 2040.0f : 127.5f, tuned_hz, 0,
                      GAIN_UNIT_TENTHS_DB, 0, 0, "test", "test");
    iq_ring_push(&ring, wide ? wider : narrow, wide ? 2 * got : got, 0.0);
    snap = iq_ring_extract_snapshot(&ring, 0.0, 2.0);
    rc = signal_analysis_snapshot(snap, (double)tuned_hz + offset_hz,
                                  technology, out);
    iq_snapshot_free(snap);
    iq_ring_free(&ring);
    return rc;
}

/* The container is how samples are carried and not something about the signal,
   so every figure and every sentence of a report has to survive it. Sixteen is
   a power of two, which is why these are compared exactly. */
static void test_one_signal_in_two_containers_is_one_report(void) {
    static const struct {
        const char *path;
        uint32_t rate;
        double offset_hz;
        const char *technology;
        const char *verdict;    /* NULL where only the agreement is claimed */
    } cases[] = {
        { "testfiles/carrier_75000_bare.bin", 2000000, 300000.0, "raw",
          "Bare carrier" },
        { "testfiles/gsm_arfcn_69.bin", 2000000, 400000.0, "gsm",
          "Modulated carrier" },
        { "testfiles/adsb_cpr_pair.bin", 2000000, 0.0, "adsb", NULL },
        { "testfiles/srd_remote_control_fsk.bin", 2000000, 0.0, "srd", NULL },
    };

    for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        struct signal_analysis_result a, b;
        const char *p = cases[c].path;
        int rc = report_through_ring(p, cases[c].rate, cases[c].offset_hz,
                                     cases[c].technology, 0, &a);
        if (rc == 1) {
            check_skip(p);
            continue;
        }
        check_msg(rc == 0, "%s: no report in 8 bits\n", p);
        rc = report_through_ring(p, cases[c].rate, cases[c].offset_hz,
                                 cases[c].technology, 1, &b);
        check_msg(rc == 0, "%s: no report in 16 bits\n", p);

        if (cases[c].verdict)
            check_str(p, a.verdict_summary, cases[c].verdict);
        check_str("same verdict", b.verdict_summary, a.verdict_summary);
        check_str("same carrier sentence", b.carrier_finding,
                  a.carrier_finding);
        check_str("same standing sentence", b.standing_sentence,
                  a.standing_sentence);
        check_str("same envelope sentence", b.envelope_finding,
                  a.envelope_finding);
        check_str("same technology sentence", b.technology_finding,
                  a.technology_finding);
        check_msg(a.carrier_offset_hz == b.carrier_offset_hz &&
                      a.carrier_over_noise_db == b.carrier_over_noise_db &&
                      a.carrier_power_fraction == b.carrier_power_fraction,
                  "%s: carrier %.3f Hz %.3f dB %.4f in 8 bits, "
                  "%.3f Hz %.3f dB %.4f in 16\n", p,
                  a.carrier_offset_hz, a.carrier_over_noise_db,
                  a.carrier_power_fraction, b.carrier_offset_hz,
                  b.carrier_over_noise_db, b.carrier_power_fraction);
        check_msg(a.envelope_valid == b.envelope_valid &&
                      a.envelope_variation == b.envelope_variation &&
                      a.peak_over_mean_db == b.peak_over_mean_db,
                  "%s: envelope %.4f %.3f dB in 8 bits, %.4f %.3f dB in 16\n",
                  p, a.envelope_variation, a.peak_over_mean_db,
                  b.envelope_variation, b.peak_over_mean_db);
        check_msg(a.duration_seconds == b.duration_seconds,
                  "%s: %.3f s in 8 bits, %.3f in 16\n", p,
                  a.duration_seconds, b.duration_seconds);
    }
}

static void test_a_snapshot_that_cannot_be_read_is_refused(void) {
    struct signal_analysis_result res;
    static unsigned char bytes[8 * 2048];
    struct iq_snapshot snap;

    check_int("no snapshot, no report",
              signal_analysis_snapshot(NULL, 0.0, NULL, &res), -1);

    memset(&snap, 0, sizeof(snap));
    snap.data = bytes;
    snap.byte_count = sizeof(bytes);
    snap.pair_count = 2048;
    snap.sample_rate = 2000000;
    snap.full_scale = 1.0f;
    snap.format = SAMPLE_FORMAT_CF32;
    snap.bytes_per_pair = 8;
    check_int("a container nothing here reads is refused, not guessed at",
              signal_analysis_snapshot(&snap, 0.0, NULL, &res), -1);
}

int main(void) {
    test_one_signal_in_two_containers_is_one_report();
    test_a_snapshot_that_cannot_be_read_is_refused();
    test_bare_carrier_analysis();
    test_modulated_carrier_analysis();
    test_pulsed_signal_analysis();
    test_refusals_and_invalid_inputs();
    return check_report("retrospective signal analysis");
}
