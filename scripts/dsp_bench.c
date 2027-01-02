/*
 * dsp_bench.c - what the DSP actually costs, per sample block.
 *
 * The question this answers is whether any of it is near the budget. One
 * block is 131072 I/Q pairs, 65.5 ms of signal at 2 MS/s, and blocks
 * arrive at about 15 per second. Everything the program does to a block --
 * conversion, statistics, spectrum, decode -- has to fit inside that 65.5 ms,
 * or the acquisition slot starts overwriting blocks before they are looked at,
 * which the HUD counts.
 *
 * Anything reported here at a few per cent of the budget is not worth
 * optimising, with SIMD or otherwise: the receiver is the bottleneck. Anything
 * approaching it is.
 *
 * Build/run:
 *     make bench-dsp                       # as the program is built, -O2
 *     make bench-dsp BENCH_ARCH=-march=native   # with this machine's SIMD
 */
#include "core/sdr_dsp.h"
#include "tech/fm_dsp.h"
#include "tech/adsb_dsp.h"
#include "tech/gsm_dsp.h"
#include "tech/lte_dsp.h"
#include "tech/lte_mib.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "probe_capture.h"
#include "tech/wifi_stream.h"
#include "../tests/wifi_b_tx.h"
#include "../tests/wifi_frames.h"

#define BLOCK_PAIRS SAMPLE_BLOCK_PAIRS
#define SAMPLE_RATE 2000000.0
#define BLOCK_MS (BLOCK_PAIRS / SAMPLE_RATE * 1000.0)
#define SURVEY_BINS 8192

/* What the block load_block() last filled holds, and its length in bytes. */
static struct device_profile g_probe_device;
static size_t g_block_bytes;

static double now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}

static void report(const char *stage, double total_ms, int runs) {
    double per = total_ms / (double)runs;
    printf("  %-34s %8.3f ms/block   %6.2f%% of the budget\n", stage, per,
           100.0 * per / BLOCK_MS);
}

/* Fill a block from a capture, looping it if the file is short. Raw bytes,
   because the conversion is one of the stages timed. */
static void load_block(const char *path, unsigned char *raw) {
    FILE *f;
    size_t filled = 0;

    if (probe_capture_profile(path, SAMPLE_RATE, &g_probe_device) < 0)
        exit(1);
    f = fopen(path, "rb");
    if (!f) {
        g_probe_device = device_profile_capture(
            "noise", SAMPLE_FORMAT_U8,
            device_default_full_scale(SAMPLE_FORMAT_U8), 0.0, 0);
        g_block_bytes = BLOCK_PAIRS * g_probe_device.bytes_per_pair;
        fprintf(stderr, "Cannot open %s; using noise instead.\n", path);
        for (size_t i = 0; i < g_block_bytes; i++)
            raw[i] = (unsigned char)(127 + (rand() % 9) - 4);
        return;
    }
    g_block_bytes = BLOCK_PAIRS * g_probe_device.bytes_per_pair;
    while (filled < g_block_bytes) {
        /* Whole pairs, so a short file wraps between two and not inside one. */
        size_t width = g_probe_device.bytes_per_pair;
        size_t got = width * fread(raw + filled, width,
                                   (g_block_bytes - filled) / width, f);
        if (got == 0) {
            if (filled == 0 || fseek(f, 0, SEEK_SET) != 0)
                break;
            continue;
        }
        filled += got;
    }
    fclose(f);
}

/* ---- WiFi ---- */

#define WIFI_LOOK 2000000            /* 100 ms */

static void nobody(void *context, const struct wifi_heard *heard) {
    *(int *)context += heard->read;
}

/* What 100 ms of this costs, and how many frames of it read. */
static double wifi_cost(const float *i, const float *q, int *read) {
    struct wifi_listener to = { nobody, NULL, read };
    struct wifi_stream *s = wifi_stream_make();
    const int times = 5;
    double start;
    int n, k;

    *read = 0;
    start = now_ms();
    for (n = 0; n < times; n++)
        for (k = 0; k + BLOCK_PAIRS <= WIFI_LOOK; k += BLOCK_PAIRS)
            wifi_stream_feed(s, i + k, q + k, BLOCK_PAIRS,
                             (uint64_t)(n * (WIFI_LOOK / BLOCK_PAIRS)) *
                                     BLOCK_PAIRS + (uint64_t)k, &to);
    start = now_ms() - start;
    wifi_stream_free(s);
    *read /= times;
    return start / times;
}

/*
 * The detector over quiet air, which is the price of every sample, and what a
 * frame of 1000 octets adds to it, against the time the frame is on the air.
 */
static void wifi_path(void) {
    static const struct { int ofdm, rate; const char *name; } rates[] = {
        { 1, 0, "6 Mb/s" }, { 1, 4, "24 Mb/s" }, { 1, 7, "54 Mb/s" },
        { 0, 10, "1 Mb/s, 802.11b" }, { 0, 110, "11 Mb/s, 802.11b" }
    };
    static uint8_t body[1000];
    const double look_ms = (double)(WIFI_LOOK / BLOCK_PAIRS * BLOCK_PAIRS) /
                           WIFI_RATE_HZ * 1e3;
    float *i = malloc(WIFI_LOOK * sizeof(*i));
    float *q = malloc(WIFI_LOOK * sizeof(*q));
    struct wifi_octets f = wifi_data(1, 2, 1, body, 1000);
    double quiet = 0.0;
    size_t r;

    printf("\nWiFi, at 20 MS/s, where a block lasts %.2f ms\n",
           BLOCK_PAIRS * 1e3 / WIFI_RATE_HZ);
    for (r = 0; i && q && r <= sizeof(rates) / sizeof(*rates); r++) {
        uint32_t seed = 4;
        /* The one sender is at 100 and the other at 1. */
        double noise = r && !rates[r - 1].ofdm ? 0.01 : 1.0;
        double cost, air_ms = 0.0;
        int n, read;

        for (n = 0; n < WIFI_LOOK; n++) {
            i[n] = (float)(noise * wifi_tx_normal(&seed));
            q[n] = (float)(noise * wifi_tx_normal(&seed));
        }
        for (n = 20000; r; ) {
            struct wifi_tx_path path = { .snr_db = 200,
                                         .offset_hz = 15e3 };
            size_t pairs;

            if (rates[r - 1].ofdm) {
                struct wifi_tx *tx = wifi_tx_frame(rates[r - 1].rate, f.at,
                                                   f.length, 33);
                pairs = wifi_tx_pairs(tx);
                if (n + pairs < WIFI_LOOK)
                    wifi_tx_send(tx, &path, i + n, q + n, pairs, 0);
                free(tx);
            } else {
                struct wifi_b_tx *tx = wifi_b_frame(rates[r - 1].rate, f.at,
                                                    f.length, 0, 0);
                pairs = wifi_b_pairs(tx);
                if (n + pairs < WIFI_LOOK)
                    wifi_b_send(tx, &path, i + n, q + n, pairs, 0);
                free(tx);
            }
            air_ms = (double)pairs * 1e3 / WIFI_RATE_HZ;
            if (n + pairs >= WIFI_LOOK)
                break;
            n += (int)pairs + 2000;
        }
        cost = wifi_cost(i, q, &read);
        if (!r) {
            quiet = cost;
            printf("  %-34s %8.3f ms/block   %6.2f%% of the time\n",
                   "quiet air", cost * BLOCK_PAIRS / WIFI_RATE_HZ * 1e3 /
                                    look_ms, 100.0 * cost / look_ms);
            continue;
        }
        printf("  a frame at %-23s %8.3f ms more    %6.2f%% of its %.2f ms "
               "(%d read)\n", rates[r - 1].name,
               read ? (cost - quiet) / read : 0.0,
               read ? 100.0 * (cost - quiet) / read / air_ms : 0.0, air_ms,
               read);
    }
    free(i);
    free(q);
}

int main(int argc, char **argv) {
    static unsigned char raw[SAMPLE_BLOCK_BYTES_MAX];
    static float i_samples[BLOCK_PAIRS];
    static float q_samples[BLOCK_PAIRS];
    static float magnitudes[BLOCK_PAIRS];
    static float workspace[BLOCK_PAIRS];
    static float peaks[BLOCK_PAIRS];
    static float average[SDR_DSP_FFT_SIZE];
    static float maximum[SDR_DSP_FFT_SIZE];
    static float survey[SURVEY_BINS];
    static struct sdr_peak found[512];
    static struct sdr_dsp dsp;
    const char *adsb_path = argc > 1 ? argv[1] : "testfiles/adsb_cpr_pair.bin";
    const char *gsm_path = argc > 2 ? argv[2] : "testfiles/gsm_arfcn_73.bin";
    const int runs = 40;
    double start;
    size_t pairs;

    sdr_dsp_init(&dsp);
    load_block(adsb_path, raw);

    printf("One block is %zu pairs, %.1f ms of signal at %.0f S/s.\n",
           (size_t)BLOCK_PAIRS, BLOCK_MS, SAMPLE_RATE);
    printf("Every stage below runs once per block in the frame loop.\n\n");
    printf("ADS-B path (%s)\n", adsb_path);

    start = now_ms();
    for (int r = 0; r < runs; r++)
        pairs = sdr_dsp_convert_iq(&g_probe_device, raw, g_block_bytes, i_samples, q_samples,
                                   magnitudes, BLOCK_PAIRS);
    report("byte -> I/Q + magnitude", now_ms() - start, runs);

    struct sdr_signal_stats stats;
    start = now_ms();
    for (int r = 0; r < runs; r++)
        sdr_dsp_signal_stats(i_samples, q_samples, magnitudes, pairs,
                             workspace, g_probe_device.full_scale, &stats);
    report("signal statistics (two percentiles)", now_ms() - start, runs);

    start = now_ms();
    for (int r = 0; r < runs; r++)
        sdr_dsp_peak_bins(magnitudes, pairs, peaks, 1600);
    report("magnitude peak bins", now_ms() - start, runs);

    start = now_ms();
    for (int r = 0; r < runs; r++)
        sdr_dsp_remove_dc(i_samples, q_samples, pairs);
    report("DC removal", now_ms() - start, runs);

    start = now_ms();
    for (int r = 0; r < runs; r++)
        sdr_dsp_spectrum(&dsp, i_samples, q_samples, pairs, SDR_DSP_FFT_SIZE,
                         g_probe_device.full_scale,
                         average, maximum);
    report("spectrum: 64 x 2048-point FFT", now_ms() - start, runs);

    struct adsb_decoder decoder;
    struct adsb_message messages[64];
    adsb_decoder_init(&decoder);
    start = now_ms();
    for (int r = 0; r < runs; r++)
        adsb_demod(&decoder, magnitudes, pairs, 0.0, messages, 64, NULL, NULL);
    report("Mode S demodulation", now_ms() - start, runs);

    /* The survey's peak search, over a full array of measured bins. */
    for (int i = 0; i < SURVEY_BINS; i++)
        survey[i] = -95.0f + (float)(rand() % 200) / 100.0f;
    for (int i = 0; i < SURVEY_BINS; i += 97)
        survey[i] = -40.0f;
    start = now_ms();
    for (int r = 0; r < runs; r++)
        {
            struct sdr_peak_gate gate = { 8.0f, 8.0f, 20.0f };
            sdr_dsp_find_peaks(survey, SURVEY_BINS, -300.0f, &gate,
                               workspace, found, 512);
        }
    report("survey peak search (8192 bins)", now_ms() - start, runs);

    /* GSM is a different capture and only runs in its own view. */
    load_block(gsm_path, raw);
    pairs = sdr_dsp_convert_iq(&g_probe_device, raw, g_block_bytes, i_samples, q_samples,
                               magnitudes, BLOCK_PAIRS);
    struct gsm_sch_result sch;
    struct gsm_sch_symbols symbols;
    start = now_ms();
    for (int r = 0; r < runs; r++)
        gsm_sch_decode(i_samples, q_samples, pairs, SAMPLE_RATE, 400000.0,
                       GSM_OPT_FILTER | GSM_OPT_FINECFO | GSM_OPT_TRELLIS,
                       &sch, &symbols);
    printf("\nGSM path (%s)\n", gsm_path);
    report("SCH decode, all refinements", now_ms() - start, runs);

    start = now_ms();
    for (int r = 0; r < runs; r++)
        gsm_sch_decode(i_samples, q_samples, pairs, SAMPLE_RATE, 400000.0, 0,
                       &sch, &symbols);
    report("SCH decode, no refinements", now_ms() - start, runs);

    struct gsm_fcch_result fcch;
    start = now_ms();
    for (int r = 0; r < runs; r++)
        gsm_fcch_detect(i_samples, q_samples, pairs, SAMPLE_RATE, 67708.0,
                        GSM_FCCH_SEARCH_HALF_HZ, &fcch);
    report("FCCH tone detection", now_ms() - start, runs);

    /* FM runs three passes over every sample of the block, and a listener
       hears each block that is lost. */
    load_block("testfiles/fm_rds_tsf.bin", raw);
    pairs = sdr_dsp_convert_iq(&g_probe_device, raw, g_block_bytes, i_samples,
                               q_samples, magnitudes, BLOCK_PAIRS);
    {
        static float multiplex[BLOCK_PAIRS];
        static float bb_i[8192], bb_q[8192];
        static int16_t sound[2 * 8192];
        static struct fm_audio audio;
        static struct fm_rds_front front;
        /* What the capture was taken at. The view runs at the house rate, so
           these are reported against that block and not this one's 64 ms. */
        const double rate = 2048000.0;
        size_t n = 0;

        printf("\nFM path (testfiles/fm_rds_tsf.bin, "
               "against a block at the house rate)\n");
        start = now_ms();
        for (int r = 0; r < runs; r++)
            n = fm_discriminate_f(i_samples, q_samples, pairs, multiplex,
                                  BLOCK_PAIRS);
        report("discriminator", now_ms() - start, runs);

        fm_audio_init(&audio, rate);
        start = now_ms();
        for (int r = 0; r < runs; r++)
            fm_audio_decode(&audio, multiplex, n, NULL, sound, 8192);
        report("sound, in stereo", now_ms() - start, runs);

        fm_rds_front_init(&front, rate);
        start = now_ms();
        for (int r = 0; r < runs; r++)
            fm_rds_front_feed(&front, multiplex, n, bb_i, bb_q, 8192);
        report("RDS front end", now_ms() - start, runs);
    }

    /*
     * LTE is a different capture, a different sample rate, and -- because the
     * rate is lower -- a different budget: the same 131072 pairs cover 68.3 ms
     * at 1.92 MS/s rather than 65.5 at 2. It is reported against its own.
     */
    load_block("testfiles/lte_b20_pci28.bin", raw);
    pairs = sdr_dsp_convert_iq(&g_probe_device, raw, g_block_bytes, i_samples, q_samples,
                               magnitudes, BLOCK_PAIRS);
    {
        const double lte_budget_ms =
            (double)BLOCK_PAIRS / LTE_SAMPLE_RATE_HZ * 1000.0;
        struct lte_cell cell;
        struct lte_pss_result pss;
        float soft[LTE_PBCH_SOFT_BITS];
        struct lte_mib mib;
        int lte_runs = runs < 4 ? runs : 4;   /* the search is the slow one */
        double per;

        printf("\nLTE path (testfiles/lte_b20_pci28.bin, "
               "%.1f ms to a block at 1.92 MS/s)\n", lte_budget_ms);

        start = now_ms();
        for (int r = 0; r < lte_runs; r++)
            lte_pss_detect(i_samples, q_samples, pairs, LTE_SAMPLE_RATE_HZ,
                           &pss, NULL);
        per = (now_ms() - start) / lte_runs;
        printf("  %-34s %8.3f ms/block   %6.2f%% of the budget\n",
               "PSS search (13 half-frames, 3 roots)", per,
               100.0 * per / lte_budget_ms);

        start = now_ms();
        for (int r = 0; r < lte_runs; r++)
            lte_cell_search(i_samples, q_samples, pairs, LTE_SAMPLE_RATE_HZ,
                            &cell, NULL);
        per = (now_ms() - start) / lte_runs;
        printf("  %-34s %8.3f ms/block   %6.2f%% of the budget\n",
               "cell search (PSS, SSS, refinement)", per,
               100.0 * per / lte_budget_ms);

        if (cell.detected) {
            start = now_ms();
            for (int r = 0; r < runs; r++)
                lte_pbch_soft_bits(i_samples, q_samples, pairs,
                                   LTE_SAMPLE_RATE_HZ, &cell,
                                   cell.subframe0_start, 2, soft, NULL);
            per = (now_ms() - start) / runs;
            printf("  %-34s %8.3f ms/block   %6.2f%% of the budget\n",
                   "broadcast channel, soft bits", per,
                   100.0 * per / lte_budget_ms);

            start = now_ms();
            for (int r = 0; r < runs; r++)
                lte_mib_decode(soft, cell.pci, &mib);
            per = (now_ms() - start) / runs;
            printf("  %-34s %8.3f ms/block   %6.2f%% of the budget\n",
                   "  and the message behind them", per,
                   100.0 * per / lte_budget_ms);
        }

        /*
         * And what one block of --lte-chain actually runs, which is not the
         * same as what the cell search costs. Each of these reads symbols and
         * runs its own transforms; they were added one at a time and nobody
         * added them up.
         */
        if (cell.detected) {
            struct lte_cell carrier[LTE_MAX_CELLS_PER_CARRIER];
            struct lte_reference_power power;
            struct lte_channel_shape shape;
            float coherence[LTE_PORT_COUNT];

            puts("  what one --lte-chain block runs on top of that");

            start = now_ms();
            for (int r = 0; r < lte_runs; r++)
                lte_cell_search_all(i_samples, q_samples, pairs,
                                    LTE_SAMPLE_RATE_HZ, g_probe_device.full_scale, carrier,
                                    LTE_MAX_CELLS_PER_CARRIER, NULL);
            per = (now_ms() - start) / lte_runs;
            printf("  %-34s %8.3f ms/block   %6.2f%% of the budget\n",
                   "  every cell on the carrier", per,
                   100.0 * per / lte_budget_ms);

            start = now_ms();
            for (int r = 0; r < runs; r++)
                lte_reference_power(i_samples, q_samples, pairs,
                                    LTE_SAMPLE_RATE_HZ, g_probe_device.full_scale, &cell, &power);
            per = (now_ms() - start) / runs;
            printf("  %-34s %8.3f ms/block   %6.2f%% of the budget\n",
                   "  reference power, x3 a block", per,
                   100.0 * per / lte_budget_ms);

            start = now_ms();
            for (int r = 0; r < runs; r++)
                lte_port_coherence(i_samples, q_samples, pairs,
                                   LTE_SAMPLE_RATE_HZ, &cell, coherence);
            per = (now_ms() - start) / runs;
            printf("  %-34s %8.3f ms/block   %6.2f%% of the budget\n",
                   "  port coherence, x2 a block", per,
                   100.0 * per / lte_budget_ms);

            start = now_ms();
            for (int r = 0; r < runs; r++)
                lte_channel_shape(i_samples, q_samples, pairs,
                                  LTE_SAMPLE_RATE_HZ, g_probe_device.full_scale, &cell, &shape);
            per = (now_ms() - start) / runs;
            printf("  %-34s %8.3f ms/block   %6.2f%% of the budget\n",
                   "  channel shape", per, 100.0 * per / lte_budget_ms);
        }
    }

    wifi_path();

    puts("\nA stage at a few per cent of the budget is not where the time");
    puts("goes; the receiver delivers one block every 65.5 ms whatever the");
    puts("program does with it.");
    return 0;
}
