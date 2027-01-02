/*
 * What the WiFi receiver makes of a recording at 20 MS/s, frame by frame and
 * then stage by stage.
 *
 *     make probe-wifi FILE_WIFI=captures/x.bin
 *     make probe-wifi FILE_WIFI=captures/x.bin SHOW_WIFI=names
 *
 * Names and addresses are printed only when asked for: they are other people's
 * (docs/adr/0033-*), so do not commit them or paste them anywhere.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "probe_capture.h"
#include "tech/wifi_frame.h"
#include "tech/wifi_stream.h"

struct tally {
    int names;
    int kinds[WIFI_KIND_COUNT], formats[WIFI_FORMAT_COUNT];
    int tried[60], read[60];         /* by Mb/s, 5.5 as 5 */
    double other, covered;
    int uses;
};

static void took(void *context, const struct wifi_heard *heard) {
    struct tally *tally = context;
    struct wifi_frame frame;
    char address[18], name[WIFI_NAME_TEXT_MAX];
    int rate = heard->rate_kbps / 1000;

    printf("frame ms %.3f us %u format %s rate %.1f octets %d snr_db %.1f "
           "offset_hz %+.0f", heard->at * 1e3 / WIFI_RATE_HZ,
           heard->pairs / 20, wifi_format_name(heard->format),
           heard->rate_kbps / 1e3, heard->length, heard->snr_db,
           heard->offset_hz);
    tally->formats[heard->format]++;
    tally->covered += heard->pairs;
    if (rate) {
        tally->tried[rate]++;
        tally->read[rate] += heard->read;
    }
    if (!rate) {
        printf(" width %d unread\n", heard->width_mhz);
        return;
    }
    if (!heard->read || wifi_frame_read(heard->octets, heard->length, &frame)) {
        printf(" failed\n");
        return;
    }
    tally->kinds[frame.kind]++;
    printf(" read %s", wifi_kind_name(frame.kind));
    if (frame.has_details)
        printf(" channel %d width %d security %s hidden %d",
               frame.details.channel, frame.details.width_mhz,
               wifi_security_name(frame.details.security),
               frame.details.hidden);
    if (tally->names) {
        if (frame.from >= 0) {
            wifi_address_text(frame.address[frame.from], address);
            printf(" from %s", address);
        }
        if (frame.to >= 0) {
            wifi_address_text(frame.address[frame.to], address);
            printf(" to %s", address);
        }
        if (frame.has_details) {
            wifi_name_text(frame.details.name, frame.details.name_length, name,
                           sizeof(name));
            printf(" name %s", name);
        }
    }
    printf("\n");
}

static void used(void *context, const struct wifi_use *use) {
    struct tally *tally = context;

    tally->other += use->other;
    tally->uses++;
}

int main(int argc, char **argv) {
    static struct tally tally;
    struct wifi_listener to = { took, used, &tally };
    const struct wifi_funnel *funnel;
    struct device_profile device;
    struct wifi_stream *stream = wifi_stream_make();
    float *i = malloc(SAMPLE_BLOCK_PAIRS * sizeof(*i));
    float *q = malloc(SAMPLE_BLOCK_PAIRS * sizeof(*q));
    uint64_t at = 0;
    clock_t spent = 0;
    size_t got;
    FILE *file;
    int n;

    if (argc < 2) {
        fprintf(stderr, "usage: wifi_probe capture.bin [names]\n");
        return 2;
    }
    tally.names = argc > 2 && !strcmp(argv[2], "names");
    file = probe_capture_open(argv[1], WIFI_RATE_HZ, &device);
    if (!file || !stream || !i || !q)
        return 1;
    while ((got = probe_capture_read(file, &device, i, q, NULL,
                                     SAMPLE_BLOCK_PAIRS))) {
        clock_t began = clock();

        wifi_stream_feed(stream, i, q, got, at, &to);
        spent += clock() - began;
        at += got;
    }
    funnel = wifi_stream_funnel(stream);
    printf("\nopened %llu, a preamble in %llu, a signal field in %llu, "
           "%llu newer, %llu read, %llu failed their check\n",
           (unsigned long long)funnel->opened,
           (unsigned long long)funnel->preambles,
           (unsigned long long)funnel->signals,
           (unsigned long long)funnel->unread,
           (unsigned long long)funnel->read,
           (unsigned long long)funnel->failed);
    for (n = 0; n < 60; n++)
        if (tally.tried[n])
            printf("rate %d%s Mb/s read %d of %d\n", n, n == 5 ? ".5" : "",
                   tally.read[n], tally.tried[n]);
    for (n = 0; n < WIFI_KIND_COUNT; n++)
        if (tally.kinds[n])
            printf("kind %s %d\n", wifi_kind_name(n), tally.kinds[n]);
    for (n = WIFI_FORMAT_N; n < WIFI_FORMAT_COUNT; n++)
        if (tally.formats[n])
            printf("format %s %d, not read\n", wifi_format_name(n),
                   tally.formats[n]);
    printf("air in frames %.1f%%, energy with no frame %.1f%%\n",
           at ? 100.0 * tally.covered / (double)at : 0.0,
           tally.uses ? 100.0 * tally.other / tally.uses : 0.0);
    printf("took %.3f s for %.3f s of signal\n",
           (double)spent / CLOCKS_PER_SEC, (double)at / WIFI_RATE_HZ);
    fclose(file);
    wifi_stream_free(stream);
    return 0;
}
