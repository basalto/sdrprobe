#include "check.h"
#include "tech/gsm_dsp.h"
#include "core/sdr_dsp.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "core/capture_sidecar.h"
#include "core/device_profile.h"

#define PI_F 3.14159265358979323846f

/* GSM calibration exercises the plugin's channel map plus the generic centroid
   estimate and PPM correction it reuses from sdr_dsp. */
/* The receiver these were written against: an 8-bit container at 127.5 full
   scale. Set in main() rather than initialised here, because it comes from
   device_profile_rtlsdr() and that is a function. */
static struct device_profile g_probe_device;

static void test_cellular_calibration(void) {
    uint32_t frequency = 0;
    check_size("GSM 900 ARFCN 113",
               (size_t)gsm_downlink_hz(113, &frequency), 1);
    check_size("GSM 900 ARFCN 113 frequency", frequency, 957600000U);
    check_size("GSM 900 ARFCN 117",
               (size_t)gsm_downlink_hz(117, &frequency), 1);
    check_size("GSM 900 ARFCN 117 frequency", frequency, 958400000U);
    check_size("GSM 900 ARFCN 120",
               (size_t)gsm_downlink_hz(120, &frequency), 1);
    check_size("GSM 900 ARFCN 120 frequency", frequency, 959000000U);
    check_size("invalid GSM 900 ARFCN",
               (size_t)gsm_downlink_hz(125, &frequency), 0);

    float spectrum[101];
    float calibration_workspace[101];
    const double lower = 957000000.0;
    const double upper = 958000000.0;
    const double actual = 957620000.0;
    for (size_t n = 0; n < 101; n++) {
        double bin_frequency = lower + (upper - lower) * n / 101.0;
        double distance = (bin_frequency - actual) / 45000.0;
        spectrum[n] = -90.0f + (float)(45.0 * exp(-0.5 * distance * distance));
    }
    struct sdr_channel_estimate estimate;
    check_size("cellular channel estimate",
               (size_t)sdr_dsp_estimate_channel_center(
                   spectrum, 101, lower, upper, 957600000.0, 100000.0,
                   50000.0, calibration_workspace, &estimate), 1);
    check_close("cellular measured center",
                (float)estimate.measured_frequency_hz,
                (float)actual, 2500.0f);
    check_close("cellular peak", estimate.peak_dbfs, -45.0f, 0.25f);
    check_close("cellular floor", estimate.floor_dbfs, -90.0f, 1.0f);
    check_close("cellular prominence", estimate.prominence_db, 45.0f, 1.0f);

    for (size_t n = 0; n < 101; n++)
        spectrum[n] = -80.0f;
    check_size("flat spectrum rejected",
               (size_t)sdr_dsp_estimate_channel_center(
                   spectrum, 101, lower, upper, 957600000.0, 100000.0,
                   20000.0, calibration_workspace, &estimate), 0);
}

static void test_fcch_detection(void) {
    const double sample_rate = 2000000.0;
    const double target = 400000.0 + GSM_FCCH_TONE_HZ; /* ~467708 Hz */
    const double tone = 460000.0;                      /* within window */
    const size_t count = 8192;
    const size_t tone_start = 1000;
    const size_t tone_len = 1600;
    float *i = malloc(count * sizeof(*i));
    float *q = malloc(count * sizeof(*q));
    struct gsm_fcch_result result;

    if (!i || !q) {
        fprintf(stderr, "fcch allocation failed\n");
        exit(2);
    }

    srand(1);
    for (size_t n = 0; n < count; n++) {
        i[n] = 40.0f * ((float)rand() / (float)RAND_MAX - 0.5f);
        q[n] = 40.0f * ((float)rand() / (float)RAND_MAX - 0.5f);
    }
    for (size_t n = 0; n < tone_len; n++) {
        double phase = 2.0 * PI_F * tone * (double)n / sample_rate;
        i[tone_start + n] = 60.0f * (float)cos(phase);
        q[tone_start + n] = 60.0f * (float)sin(phase);
    }

    check_size("FCCH detected",
               (size_t)gsm_fcch_detect(i, q, count, sample_rate,
                                       target, 30000.0, &result), 1);
    check_close("FCCH tone frequency", (float)result.tone_frequency_hz,
                (float)tone, 200.0f);

    /* Noise only: no coherent tone, so no detection. */
    srand(2);
    for (size_t n = 0; n < count; n++) {
        i[n] = 40.0f * ((float)rand() / (float)RAND_MAX - 0.5f);
        q[n] = 40.0f * ((float)rand() / (float)RAND_MAX - 0.5f);
    }
    check_size("FCCH rejects noise",
               (size_t)gsm_fcch_detect(i, q, count, sample_rate,
                                       target, 30000.0, &result), 0);

    /* Tone present but outside the search window. */
    for (size_t n = 0; n < tone_len; n++) {
        double phase = 2.0 * PI_F * 100000.0 * (double)n / sample_rate;
        i[tone_start + n] = 60.0f * (float)cos(phase);
        q[tone_start + n] = 60.0f * (float)sin(phase);
    }
    check_size("FCCH rejects out-of-window tone",
               (size_t)gsm_fcch_detect(i, q, count, sample_rate,
                                       target, 30000.0, &result), 0);

    free(i);
    free(q);
}

/*
 * A neighbour in the span does not move the tone.
 *
 * On air ARFCN 9 read about 600 Hz lower when the receiver was tuned 200 kHz
 * higher, and was refused as a line that follows the receiver. The estimate
 * was the mean frequency of everything in the 2 MHz, and the rest of the span
 * sits somewhere else at every tuning. Here a neighbour at a tenth of the
 * tone's amplitude, fixed on the air, is heard from both.
 */
/* The same tone, 20 dB over the noise in its own 200 kHz, at the rate a 5G
   scan leaves the receiver at and at the one it is measured at instead. */
static int tone_heard(uint32_t rate) {
    enum { COUNT = 131072 };
    static float i[COUNT], q[COUNT];
    double noise = sqrt(0.01 * rate / 200e3);
    struct gsm_fcch_result result;
    unsigned seed = 1;
    int n, k;

    for (n = 0; n < COUNT; n++) {
        double turn = 2.0 * M_PI * 467708.0 * n / rate, sum[2] = { 0.0, 0.0 };

        /* Twelve uniform draws a side: near enough Gaussian, variance 1. */
        for (k = 0; k < 24; k++) {
            seed = seed * 1103515245u + 12345u;
            sum[k & 1] += (double)(seed >> 16 & 0x7fff) / 32768.0 - 0.5;
        }
        i[n] = (float)(cos(turn) + noise * sum[0] * M_SQRT1_2);
        q[n] = (float)(sin(turn) + noise * sum[1] * M_SQRT1_2);
    }
    return gsm_fcch_detect(i, q, COUNT, rate, 467708.0,
                           GSM_FCCH_SEARCH_HALF_HZ, &result);
}

static void test_measuring_rate(void) {
    check_int("a wide span does not hide the tone", tone_heard(15360000), 1);
    check_int("nor does the rate it is brought to",
              tone_heard(gsm_measuring_rate(15360000)), 1);
    check_int("an RTL-SDR's rate is left alone",
              (int)gsm_measuring_rate(2048000), 2048000);
    check_int("and its fastest", (int)gsm_measuring_rate(3200000), 3200000);
}

static void test_fcch_beside_a_neighbour(void) {
    enum { COUNT = 8192 };
    static float i[COUNT], q[COUNT];
    const double rate = 2000000.0;
    const double tone = 400000.0 + GSM_FCCH_TONE_HZ, neighbour = -500000.0;
    int look;

    for (look = 0; look < 2; look++) {
        double shift = 200000.0 * (double)look;
        struct gsm_fcch_result result;

        for (size_t n = 0; n < COUNT; n++) {
            double t = 2.0 * PI_F * (double)n / rate;
            double a = (tone - shift) * t, b = (neighbour - shift) * t;

            i[n] = (float)(60.0 * cos(a) + 6.0 * cos(b));
            q[n] = (float)(60.0 * sin(a) + 6.0 * sin(b));
        }
        check_int("the tone is found",
                  gsm_fcch_detect(i, q, COUNT, rate, tone - shift,
                                  GSM_FCCH_SEARCH_HALF_HZ, &result), 1);
        check_close("where it is, whatever shares the span",
                    (float)(result.tone_frequency_hz + shift - tone), 0.0f,
                    50.0f);
    }
}

/* A carrier of random data at `hz`, added to what is there. MSK: a quarter turn
   a bit either way, so its envelope is constant as GSM's nearly is. */
static void add_traffic(float *i, float *q, size_t from, size_t to, double hz,
                        double amplitude, unsigned *seed) {
    const double rate = 2000000.0, bit = 2000000.0 / GSM_SYMBOL_RATE_HZ;
    double phase = 0.0, next = 0.0, turn = 0.0;
    size_t n;

    for (n = from; n < to; n++) {
        if ((double)(n - from) >= next) {
            *seed = *seed * 1103515245u + 12345u;
            turn = (*seed >> 16 & 1 ? 1.0 : -1.0) * M_PI / 2.0 / bit;
            next += bit;
        }
        phase += 2.0 * M_PI * hz / rate + turn;
        i[n] += (float)(amplitude * cos(phase));
        q[n] += (float)(amplitude * sin(phase));
    }
}

/*
 * Nor does a stronger one choose the moment it is read at.
 *
 * On ARFCN 9 here traffic two channels away comes and goes 10 dB over the
 * tone's carrier. The window used to be the one whose whole 2 MHz averaged out
 * nearest to a tone in reach, which need not have the tone in it: it read
 * +71 ppm, and the drift re-check said so.
 */
static void test_fcch_under_traffic(void) {
    enum { COUNT = 131072, TONE_AT = 60000, TONE_LENGTH = 1092 };
    static float i[COUNT], q[COUNT];
    const double tone = 400000.0 + GSM_FCCH_TONE_HZ;
    struct gsm_fcch_result result;
    unsigned seed = 7;
    size_t n;

    for (n = 0; n < COUNT; n++)
        i[n] = q[n] = 0.0f;
    add_traffic(i, q, 0, TONE_AT, 400000.0, 10.0, &seed);
    add_traffic(i, q, TONE_AT + TONE_LENGTH, COUNT, 400000.0, 10.0, &seed);
    for (n = 0; n < TONE_LENGTH; n++) {
        double phase = 2.0 * M_PI * tone * (double)n / 2000000.0;

        i[TONE_AT + n] += (float)(10.0 * cos(phase));
        q[TONE_AT + n] += (float)(10.0 * sin(phase));
    }
    /* Next door in half the slots, which are not the tone's, and two channels
       down with it. */
    for (n = 1154 - 8; n + 1154 <= COUNT; n += 2 * 1154)
        add_traffic(i, q, n, n + 1154, 600000.0, 30.0, &seed);
    add_traffic(i, q, TONE_AT, TONE_AT + TONE_LENGTH, 0.0, 30.0, &seed);
    check_int("found", gsm_fcch_detect(i, q, COUNT, 2000000.0, tone,
                                       GSM_FCCH_SEARCH_HALF_HZ, &result), 1);
    check_close("and it is the tone", (float)(result.tone_frequency_hz - tone),
                0.0f, 100.0f);
    /* A block of a channel with no broadcast. */
    for (n = 0; n < COUNT; n++)
        i[n] = q[n] = 0.0f;
    add_traffic(i, q, 0, COUNT, 400000.0, 10.0, &seed);
    add_traffic(i, q, 0, COUNT, 600000.0, 30.0, &seed);
    check_int("data alone is no tone",
              gsm_fcch_detect(i, q, COUNT, 2000000.0, tone,
                              GSM_FCCH_SEARCH_HALF_HZ, &result), 0);
}

/* A receiver whose crystal is 35 ppm out hears a strong cell's tone 167 kHz
   from where the channel below it would have one, and that channel is empty. */
static void test_fcch_of_the_next_channel(void) {
    enum { COUNT = 131072 };
    static float i[COUNT], q[COUNT];
    const double below = 200000.0 + GSM_FCCH_TONE_HZ;
    const double tone = below + 200000.0 - 33000.0;
    struct gsm_fcch_result result;
    size_t n;

    srand(3);
    for (n = 0; n < COUNT; n++) {
        double phase = 2.0 * M_PI * tone * (double)n / 2000000.0;

        i[n] = (float)(80.0 * cos(phase)) + (float)rand() / (float)RAND_MAX;
        q[n] = (float)(80.0 * sin(phase)) + (float)rand() / (float)RAND_MAX;
    }
    check_int("it is not the channel below's",
              gsm_fcch_detect(i, q, COUNT, 2000000.0, below,
                              GSM_FCCH_SEARCH_HALF_HZ, &result), 0);
    check_int("it is its own",
              gsm_fcch_detect(i, q, COUNT, 2000000.0, below + 200000.0,
                              GSM_FCCH_SEARCH_HALF_HZ, &result), 1);
    check_close("where it is heard", result.tone_frequency_hz, tone, 5.0);
}

/* The same on air. A block is 65 ms and a tone comes every 46. */
static void test_fcch_under_traffic_on_air(void) {
    static const char path[] = "testfiles/gsm_arfcn_9_beside_traffic.bin";
    enum { PAIRS = 131072 };
    static uint8_t raw[PAIRS * 4];
    static float i[PAIRS], q[PAIRS], magnitude[PAIRS];
    struct capture_sidecar about;
    struct device_profile device;
    FILE *file = fopen(path, "rb");
    /* The carriers in reach of this tuning, and which send a tone. */
    static const struct { int arfcn, tone; } on[] = {
        { 3, 1 }, { 4, 0 }, { 5, 1 }, { 6, 0 }, { 7, 1 }, { 8, 0 }, { 9, 1 },
        { 10, 0 }, { 11, 1 }
    };
    int found[9] = { 0 }, blocks = 0, k;
    double worst = 0.0;

    if (!file) {
        check_skip(path);
        return;
    }
    check_int("its sidecar", capture_sidecar_read(path, &about), 0);
    device = device_profile_capture(path, about.format, about.full_scale,
                                    936400000.0, 2000000);
    while (fread(raw, sizeof(raw), 1, file) == 1) {
        sdr_dsp_convert_iq(&device, raw, sizeof(raw), i, q, magnitude, PAIRS);
        blocks++;
        for (k = 0; k < 9; k++) {
            double tone = 935e6 + 200e3 * on[k].arfcn - 936.4e6 +
                          GSM_FCCH_TONE_HZ;
            struct gsm_fcch_result result;

            if (!gsm_fcch_detect(i, q, PAIRS, 2000000.0, tone,
                                 GSM_FCCH_SEARCH_HALF_HZ, &result))
                continue;
            found[k]++;
            if (fabs(result.tone_frequency_hz - tone) > worst)
                worst = fabs(result.tone_frequency_hz - tone);
        }
    }
    fclose(file);
    check_int("all of it", blocks, 16);
    for (k = 0; k < 9; k++)
        check_msg(on[k].tone ? found[k] >= blocks - 1 : !found[k],
                  "ARFCN %d: a tone in %d of %d blocks\n", on[k].arfcn,
                  found[k], blocks);
    check_msg(worst < 300.0, "a tone read %.0f Hz out\n", worst);
}

/* Round-trip: encode + MSK-modulate a full SCH burst into noisy I/Q, then
   recover the BSIC and frame number through the demod + Viterbi + parity chain.
   This proves the sync + coding path; real-signal accuracy still needs a live
   capture. */
static void test_sch_decode(void) {
    const double sample_rate = 2000000.0;
    const double carrier_offset = 400000.0;
    const int bsic = 42; /* NCC 5, BCC 2 */
    const int t1 = 100, t2 = 13, t3p = 2;
    const int t3 = 10 * t3p + 1;
    const int expected_fn = 51 * (((t3 + 26) - t2) % 26) + t3 + 51 * 26 * t1;

    uint8_t info[25];
    uint8_t coded[78];
    gsm_sch_pack_info(bsic, t1, t2, t3p, info);
    gsm_sch_encode(info, coded);

    const size_t count = 4000;
    const size_t start = 500;
    float *i = malloc(count * sizeof(*i));
    float *q = malloc(count * sizeof(*q));
    if (!i || !q) {
        fprintf(stderr, "sch allocation failed\n");
        exit(2);
    }

    srand(7);
    for (size_t n = 0; n < count; n++) {
        i[n] = 3.0f * ((float)rand() / (float)RAND_MAX - 0.5f);
        q[n] = 3.0f * ((float)rand() / (float)RAND_MAX - 0.5f);
    }
    size_t written = gsm_sch_modulate(coded, sample_rate, carrier_offset, start,
                                      i, q, count);
    check_msg(written != 0, "sch modulate wrote no samples\n");
    /* Add mild noise on top of the burst. */
    for (size_t n = start; n < start + written; n++) {
        i[n] += 3.0f * ((float)rand() / (float)RAND_MAX - 0.5f);
        q[n] += 3.0f * ((float)rand() / (float)RAND_MAX - 0.5f);
    }

    struct gsm_sch_result result;
    check_size("SCH decoded",
               (size_t)gsm_sch_decode(i, q, count, sample_rate, carrier_offset, GSM_OPT_FILTER|GSM_OPT_FINECFO|GSM_OPT_TRELLIS, &result, NULL),
               1);
    check_size("SCH BSIC", (size_t)result.bsic, (size_t)bsic);
    check_size("SCH NCC", (size_t)result.ncc, 5);
    check_size("SCH BCC", (size_t)result.bcc, 2);
    check_size("SCH T1", (size_t)result.t1, (size_t)t1);
    check_size("SCH T2", (size_t)result.t2, (size_t)t2);
    check_size("SCH T3", (size_t)result.t3, (size_t)t3);
    check_size("SCH frame number", (size_t)result.frame_number,
               (size_t)expected_fn);

    /* Noise only: no burst, so no decode. */
    srand(9);
    for (size_t n = 0; n < count; n++) {
        i[n] = 40.0f * ((float)rand() / (float)RAND_MAX - 0.5f);
        q[n] = 40.0f * ((float)rand() / (float)RAND_MAX - 0.5f);
    }
    check_size("SCH rejects noise",
               (size_t)gsm_sch_decode(i, q, count, sample_rate, carrier_offset, GSM_OPT_FILTER|GSM_OPT_FINECFO|GSM_OPT_TRELLIS, &result, NULL),
               0);

    free(i);
    free(q);
}

/* Real-capture regression: a 2 s recording of GSM 900 ARFCN 69 (948.8 MHz),
   tuned to expected - 400 kHz, must decode a stable BSIC. The frame number is
   not asserted (plain differential detection leaves residual data-field errors
   that a soft-decision trellis would remove); BSIC/NCC/BCC are reliable. Skips
   gracefully when the capture is absent. */
#define GSM_REAL_BLOCK (16 * 16384)

/* Deterministic PRNG so the synthetic channel is byte-identical every run. */
static unsigned long long sch_rng;
static double sch_urand(void) {
    sch_rng = sch_rng * 6364136223846793005ULL + 1442695040888963407ULL;
    return (double)((sch_rng >> 11) & 0x1FFFFFFFFFFFFFULL) / 9007199254740992.0;
}
static double sch_gauss(void) {
    double u1 = sch_urand(), u2 = sch_urand();
    if (u1 < 1e-12) u1 = 1e-12;
    return sqrt(-2.0 * log(u1)) * cos(2.0 * PI_F * u2);
}

/* Known fields -> encode -> MSK modulate -> a symbol-spaced 3-tap ISI channel
   -> AWGN -> decode, over many random bursts. `gsm_sch_modulate` stays an
   idealised modulator; the channel lives here in the test, so the taps can be
   the ones actually measured on testfiles/gsm_arfcn_69.bin and the noise can
   be referenced to the burst's own RMS (a per-sample SNR that means
   something). Also compares the soft-decision trellis against the hard
   fallback on the very same bursts. */
#define SCH_SYN_PAIRS 20000
#define SCH_SYN_START 4000
#define SCH_SYN_TRIALS 60
#define SCH_SYN_SNR_DB 3.0

static void test_sch_synthetic_channel(void) {
    float *ci = malloc(SCH_SYN_PAIRS * sizeof(*ci));
    float *cq = malloc(SCH_SYN_PAIRS * sizeof(*cq));
    float *ni = malloc(SCH_SYN_PAIRS * sizeof(*ni));
    float *nq = malloc(SCH_SYN_PAIRS * sizeof(*nq));
    if (!ci || !cq || !ni || !nq) {
        fprintf(stderr, "synthetic-channel allocation failed\n");
        exit(2);
    }
    const double fs = 2000000.0, offset = 400000.0;
    const double taps[3] = { 0.197, 0.928, 0.316 }; /* measured on ARFCN 69 */
    const int sps = (int)(fs / GSM_SYMBOL_RATE_HZ + 0.5);
    int soft_ok = 0, hard_ok = 0;

    sch_rng = 20260830ULL;
    for (int t = 0; t < SCH_SYN_TRIALS; t++) {
        int bsic = (int)(sch_urand() * 64);
        int t1 = (int)(sch_urand() * 2048);
        int t2 = (int)(sch_urand() * 26);
        int t3p = (int)(sch_urand() * 5);
        int t3 = 10 * t3p + 1;
        int fn = 51 * (((t3 + 26) - t2) % 26) + t3 + 51 * 26 * t1;

        uint8_t info[GSM_SCH_INFO_BITS], coded[GSM_SCH_CODED_BITS];
        gsm_sch_pack_info(bsic, t1, t2, t3p, info);
        gsm_sch_encode(info, coded);

        for (int n = 0; n < SCH_SYN_PAIRS; n++) { ci[n] = 0.0f; cq[n] = 0.0f; }
        size_t wrote = gsm_sch_modulate(coded, fs, offset, SCH_SYN_START,
                                        ci, cq, SCH_SYN_PAIRS);
        check_msg(wrote, "synthetic-channel: modulation produced nothing\n");
        if (!wrote)
            break;
        double energy = 0.0;
        for (size_t n = SCH_SYN_START; n < SCH_SYN_START + wrote &&
                                       n < SCH_SYN_PAIRS; n++)
            energy += ci[n] * ci[n] + cq[n] * cq[n];
        double rms = sqrt(energy / (double)wrote / 2.0);
        double sigma = rms / pow(10.0, SCH_SYN_SNR_DB / 20.0);

        for (int n = 0; n < SCH_SYN_PAIRS; n++) {
            double ai = 0.0, aq = 0.0;
            for (int l = 0; l < 3; l++) {
                int idx = n - (l - 1) * sps;
                if (idx < 0 || idx >= SCH_SYN_PAIRS)
                    continue;
                ai += taps[l] * ci[idx];
                aq += taps[l] * cq[idx];
            }
            ni[n] = (float)(ai + sigma * sch_gauss());
            nq[n] = (float)(aq + sigma * sch_gauss());
        }

        struct gsm_sch_result r;
        uint32_t soft = GSM_OPT_FILTER | GSM_OPT_FINECFO | GSM_OPT_TRELLIS;
        if (gsm_sch_decode(ni, nq, SCH_SYN_PAIRS, fs, offset, soft, &r, NULL) &&
            r.bsic == bsic && r.t1 == t1 && r.t2 == t2 && r.frame_number == fn)
            soft_ok++;
        if (gsm_sch_decode(ni, nq, SCH_SYN_PAIRS, fs, offset,
                           GSM_OPT_FILTER | GSM_OPT_FINECFO, &r, NULL) &&
            r.bsic == bsic && r.t1 == t1 && r.t2 == t2 && r.frame_number == fn)
            hard_ok++;
    }
    free(ci); free(cq); free(ni); free(nq);

    /* Every field, not just the BSIC: through ISI and noise the decoder must
       recover the frame number too. Measured 60/60 soft against 45/60 hard at
       3 dB, so the thresholds leave room without being vacuous. */
    check_msg(soft_ok * 100 >= SCH_SYN_TRIALS * 95,
              "synthetic-channel: soft decode recovered every field on "
              "%d/%d bursts (expected >=95%%)\n",
              soft_ok, SCH_SYN_TRIALS);
    /* The soft trellis exists to beat the hard-decision fallback; if it ever
       stops doing so on the same bursts, it is not earning its complexity. */
    check_msg(soft_ok > hard_ok,
              "synthetic-channel: soft decode %d/%d did not beat the hard "
              "path %d/%d\n",
              soft_ok, SCH_SYN_TRIALS, hard_ok, SCH_SYN_TRIALS);
}

/* Decode every block of a real capture and check the result against what the
   signal itself must satisfy: one cell's BSIC throughout, and a frame number
   that tracks real time. A wrong field layout in sch_parse still round-trips
   against an encoder that shares it -- that is how the pre-2026-08-30 layout
   survived -- so these real-signal invariants are what actually pin the bit
   positions. */
static void check_real_capture(const char *path, int bsic, int ncc, int bcc,
                               int min_decoded) {
    FILE *file = fopen(path, "rb");
    if (!file) {
        check_skip(path);
        return;
    }
    unsigned char *raw = malloc(GSM_REAL_BLOCK);
    float *i = malloc((GSM_REAL_BLOCK / 2) * sizeof(*i));
    float *q = malloc((GSM_REAL_BLOCK / 2) * sizeof(*q));
    float *mag = malloc((GSM_REAL_BLOCK / 2) * sizeof(*mag));
    if (!raw || !i || !q || !mag) {
        fprintf(stderr, "real-capture allocation failed\n");
        exit(2);
    }

    int decoded = 0, bsic_ok = 0, ordered = 1, peaked = 0;
    int first_fn = 0, last_fn = 0, min_t1 = 0, max_t1 = 0;
    size_t got;
    while ((got = fread(raw, 1, GSM_REAL_BLOCK, file)) == GSM_REAL_BLOCK) {
        size_t pairs = sdr_dsp_convert_iq(&g_probe_device, raw, GSM_REAL_BLOCK, i, q, mag,
                                          GSM_REAL_BLOCK / 2);
        struct gsm_sch_result result;
        struct gsm_sch_symbols sym;
        if (gsm_sch_decode(i, q, pairs, 2000000.0, 400000.0, GSM_OPT_FILTER|GSM_OPT_FINECFO|GSM_OPT_TRELLIS, &result, &sym)) {
            int k, best = 0;
            float next = 0.0f;
            for (k = 1; k < sym.count; k++)
                if (sym.corr[k] > sym.corr[best])
                    best = k;
            for (k = 0; k < sym.count; k++)
                if (abs(k - best) > 2 && sym.corr[k] > next)
                    next = sym.corr[k];
            /* Bit 42 is where the standard puts the training sequence. Over
               these captures the peak reads 0.50 at worst and the next one
               never passes 0.71 of it. */
            if (best == 42 && sym.corr[best] <= 1.0f &&
                sym.corr[best] > 0.4f && next < 0.8f * sym.corr[best])
                peaked++;
            if (decoded == 0) {
                first_fn = result.frame_number;
                min_t1 = max_t1 = result.t1;
            } else {
                if (result.frame_number <= last_fn)
                    ordered = 0;
                if (result.t1 < min_t1) min_t1 = result.t1;
                if (result.t1 > max_t1) max_t1 = result.t1;
            }
            last_fn = result.frame_number;
            decoded++;
            if (result.bsic == bsic && result.ncc == ncc &&
                result.bcc == bcc)
                bsic_ok++;
        }
    }
    fclose(file);
    free(raw);
    free(i);
    free(q);
    free(mag);

    check_msg(decoded >= min_decoded,
              "%s: only %d blocks decoded (expected >=%d)\n", path, decoded,
              min_decoded);
    check_msg(bsic_ok >= decoded,
              "%s: %d/%d decodes had BSIC %d (NCC %d, BCC %d)\n", path, bsic_ok,
              decoded, bsic, ncc, bcc);

    /* What the burst chart promises: one sharp peak, on a scale of one. It
       used to be scaled by the signal's own power, so that it filled any
       fixed axis from end to end. */
    check_msg(peaked == decoded,
              "%s: %d/%d decodes had one correlation peak, at bit 42\n", path,
              peaked, decoded);

    /* The frame number must track real time. A wrong field layout in
       sch_parse still round-trips against an encoder that shares it -- that
       is how the old layout survived -- so this is the check that actually
       pins the bit positions. The capture is ~2 s = ~433 frames, and the SCH
       burst advances monotonically, so the decoded frame numbers must climb
       and must not span more than the capture itself. */
    if (decoded > 1) {
        check_msg(ordered, "%s: frame numbers are not increasing\n", path);
        int span = last_fn - first_fn;
        check_msg(span >= 0 && span <= 450,
                  "%s: frame numbers span %d frames across a ~433-frame "
                  "capture\n",
                  path, span);
        /* T1 steps once per 1326 frames (~6.1 s), so a 2 s capture sees one
           value or two adjacent ones. */
        check_msg(max_t1 - min_t1 <= 1, "%s: T1 spans %d..%d over ~2 s\n", path,
                  min_t1, max_t1);
    }
}

/* The channel map both ways: a frequency in the middle of a channel names it,
   and a frequency outside the band names none. */
static void test_arfcn_for_hz(void) {
    for (unsigned int arfcn = 1; arfcn <= 124; arfcn += 17) {
        uint32_t carrier = 0;
        char name[48];
        gsm_downlink_hz(arfcn, &carrier);
        snprintf(name, sizeof(name), "arfcn %u round trip", arfcn);
        check_int(name, gsm_arfcn_for_hz((double)carrier), (long)arfcn);
        snprintf(name, sizeof(name), "arfcn %u off by 40 kHz", arfcn);
        check_int(name, gsm_arfcn_for_hz((double)carrier + 40000.0),
                  (long)arfcn);
    }
    check_int("below the band", gsm_arfcn_for_hz(900000000.0), 0);
    check_int("above the band", gsm_arfcn_for_hz(1000000000.0), 0);
    check_int("in the gap below ARFCN 1", gsm_arfcn_for_hz(935000000.0), 0);
}

int main(void) {
    g_probe_device = device_profile_rtlsdr("check", DEVICE_TUNER_R820T, NULL, 0);
    test_cellular_calibration();
    test_fcch_detection();
    test_measuring_rate();
    test_fcch_beside_a_neighbour();
    test_fcch_under_traffic();
    test_fcch_of_the_next_channel();
    test_fcch_under_traffic_on_air();
    test_sch_decode();
    test_sch_synthetic_channel();
    /* Two independent cells: the layout fix was derived from ARFCN 69, so
       ARFCN 73 is the capture that checks it generalises. */
    /* The decode-count floors are deliberately high: both captures decode
       every block, and a slack floor would hide a sensitivity regression.
       Widening the SCH carrier search back to +-100 kHz drops ARFCN 73 from
       30 to 16, which these floors catch. */
    check_real_capture("testfiles/gsm_arfcn_69.bin", 59, 7, 3, 25);
    check_real_capture("testfiles/gsm_arfcn_73.bin", 56, 7, 0, 25);
    /* A third cell, a different operator, and -- the reason it is here -- a
       BCC of 6 where the other two are 3 and 0. The BCC picks the training
       sequence every normal burst is found by, so this is the capture that
       says the demodulator works for more than the one sequence it was
       written against. */
    check_real_capture("testfiles/gsm_arfcn_113.bin", 38, 4, 6, 25);

    test_arfcn_for_hz();

    return check_report("GSM 900 module");
}
