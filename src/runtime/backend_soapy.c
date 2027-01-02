/*
 * SoapySDR, when there is a SoapySDR to talk to.
 *
 * `.scratch/device-model/issues/07-a-second-backend.md`. This file is always
 * compiled; what it contains depends on `HAVE_SOAPY`, which the Makefile
 * defaults to 0 so the gate stays runnable on a machine with no SoapySDR.
 * `make HAVE_SOAPY=1` opts in, and that is how the attached USRP B210 clone
 * (AD9361 + Kintex-7 XC7K325T) is reached: SoapySDR's C API over SoapyUHD over
 * libuhd, which is ticket 07's "one C API over every device library" hedge.
 *
 * Why SoapySDR and not libuhd's own C API: SoapyUHD is a pure C surface that
 * drops into this seam with no C++ in the build, and the same backend will
 * later drive other devices. Two SoapyUHD quirks were measured with this clone
 * and shape the code below:
 *
 *   - **Hardware time answers now, and did not always.** On UHD 4.9
 *     `getHardwareTime` timed out; on 4.11, 2026-12-28, it answers in under
 *     0.3 ms while streaming. Only `soapy_clock_status()` asks, and a refusal
 *     there costs the pulse and nothing else.
 *   - **Open with `driver=uhd` and no `fpga=` arg.** The vendor Kintex-7 image
 *     is installed as UHD's default `usrp_b210_fpga.bin`, so UHD loads it with
 *     no argument; passing `fpga=` as a device arg trips SoapySDR's matcher.
 *
 * The profile it fills in is `device_profile_b210()`, not the RTL's -- S16, a
 * provisional full scale, 50-6000 MHz, a gain-table *index* 0..76. See that
 * builder and `docs/absolute-power-reference.md` for what is measured and what
 * is still provisional.
 */

#include "core/hertz.h"
#include "runtime/device_backend.h"
#include "runtime/stream_gate.h"

#ifdef HAVE_SOAPY

#include "core/device_profile.h"
#include "core/nmea.h"

#include <SoapySDR/Device.h>
#include <SoapySDR/Formats.h>
#include <SoapySDR/Logger.h>

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/*
 * The backend's own handle. The device is SoapySDR's; the RX stream and the
 * stop flag are ours. `stop` is asked for from another thread (stream_gate.h)
 * while `stream` loops on the worker thread, exactly as the capture backend's
 * flag is -- a single word polled, no queue (ADR-0002).
 */
struct soapy_handle {
    SoapySDRDevice *dev;
    SoapySDRStream *rx;
    double ppm;            /* last requested; SoapyUHD has no reliable readback */
    int own_ppm;        /* the driver corrects for itself */
    hertz tuned_hz;  /* the frequency wanted, 0 before the first tuning */
    int has_gps;        /* a GPS the driver can read */
    int gps_pulse;      /* and its pulse is the one being timed */
    int gone;           /* a read failed: see soapy_live() */
    struct stream_gate gate;
};

/*
 * The handle, or NULL once the board has stopped answering.
 *
 * **Nothing more is asked of a board that is gone.** UHD throws from a
 * destructor when it stops the stream of a B210 that has left the USB bus, and
 * that ends the process: there is no error to return (2027-01-02, UHD 4.11).
 * What was open is left for the system to take back.
 */
static struct soapy_handle *soapy_live(const struct device_session *s) {
    struct soapy_handle *h = s ? s->handle : NULL;

    return h && !__atomic_load_n(&h->gone, __ATOMIC_SEQ_CST) ? h : NULL;
}

/*
 * What the drivers print, less one warning that is about nothing.
 *
 * A change of rate can change the converter's as well, and UHD then sets the
 * *old* rate against the new converter first, and warns when that divides by an
 * odd number: "31 = (61.44 MHz)/(2 MHz)" on the way from 2 MS/s to 15.36. The
 * rate asked for follows at once. Measured on the B210, 2027-01-01: every rate
 * this program takes ended at an even division or at none. So it is left out
 * here, and soapy_set_sample_rate() says it of the rate that stays.
 *
 * A handler for good and not around the call, since UHD logs from a thread of
 * its own and the line may come later.
 */
static void driver_log(const SoapySDRLogLevel level, const char *message) {
    static const char *const names[] = {
        "FATAL", "CRITICAL", "ERROR", "WARNING", "NOTICE", "INFO", "DEBUG",
        "TRACE"
    };

    if (level == SOAPY_SDR_WARNING &&
        strstr(message, "The requested decimation is odd"))
        return;
    if (level == SOAPY_SDR_SSI)
        fputs(message, stderr);
    else if (level >= SOAPY_SDR_FATAL && level <= SOAPY_SDR_TRACE)
        fprintf(stderr, "[%s] %s\n", names[level - SOAPY_SDR_FATAL], message);
}

/* Before the first call that loads a driver. UHD prints every line itself as
   well as handing it on, and its own copy cannot be filtered, so that one is
   turned off unless the reader has set it. */
static void listen_to_drivers(void) {
    setenv("UHD_LOG_CONSOLE_LEVEL", "off", 0);
    SoapySDR_registerLogHandler(driver_log);
}

/* RX channel 0. MIMO is out of scope for this ticket (07, "Not in scope"). */
#define SOAPY_RX_CHANNEL 0

/* Whether `name` is one of a list SoapySDR allocated, which is freed. */
static int listed(char **names, size_t count, const char *name) {
    int found = 0;
    size_t i;

    for (i = 0; i < count; i++)
        if (strcmp(names[i], name) == 0)
            found = 1;
    SoapySDRStrings_clear(&names, count);
    return found;
}

/*
 * Whether there is a GPS, and if so listen to its pulse.
 *
 * The pulse has to be *selected*: on the internal time source the device
 * makes one of its own every second, so the last pulse keeps moving with no
 * GPS connected at all. Nothing else here uses the time source, and the
 * frequency does not depend on it.
 */
static void find_gps(struct soapy_handle *h) {
    char **names;
    size_t count = 0;

    names = SoapySDRDevice_listSensors(h->dev, &count);
    h->has_gps = listed(names, count, "gps_gpgga");
    if (!h->has_gps)
        return;
    names = SoapySDRDevice_listTimeSources(h->dev, &count);
    h->gps_pulse = listed(names, count, "gpsdo") &&
                   SoapySDRDevice_setTimeSource(h->dev, "gpsdo") == 0;
}

static int soapy_open(struct device_session *s, int index,
                      struct device_profile *out) {
    SoapySDRKwargs *found;
    size_t count = 0;
    SoapySDRDevice *dev;
    struct soapy_handle *h;
    char name[DEVICE_NAME_MAX];
    char serial[DEVICE_SERIAL_MAX];

    if (!s || !out || index < 0)
        return -1;

    listen_to_drivers();
    /* Enumerate, then open the index-th. A bare make() would open whatever is
       first; this keeps `--device-index` meaning the same thing it does for
       the RTL backend. */
    found = SoapySDRDevice_enumerate(NULL, &count);
    if (!found || (size_t)index >= count) {
        if (found)
            SoapySDRKwargsList_clear(found, count);
        return -1;
    }

    /* The serial is in the enumeration kwargs -- `getHardwareInfo` on an open
       SoapyUHD device does not carry it. It is the UHD EEPROM serial, which
       installation.h decides whether to trust (a batch can share one). */
    name[0] = serial[0] = '\0';
    {
        const char *ser = SoapySDRKwargs_get(&found[index], "serial");
        if (ser)
            snprintf(serial, sizeof(serial), "%s", ser);
    }

    /* UHD's B200 driver keeps 16 USB buffers of 8 kB unless told otherwise,
       1 ms at 30.72 MS/s, and the reader was measured away for 6 to 18 ms at a
       time while it recorded. 1024 are 68 ms, and 8 MB of the 16 the kernel
       lets USB have. It overrides a uhd.conf.

       At 2 MS/s they are a second, which is more than a retune waits out, but
       only what the reader is behind by is ever in them, and the wait is
       165 ms there. */
    if (SoapySDRKwargs_set(&found[index], "num_recv_frames", "1024") != 0) {
        SoapySDRKwargsList_clear(found, count);
        return -1;
    }
    dev = SoapySDRDevice_make(&found[index]);
    SoapySDRKwargsList_clear(found, count);
    if (!dev)
        return -1;

    {
        char *key = SoapySDRDevice_getHardwareKey(dev);
        if (key) {
            snprintf(name, sizeof(name), "%s", key);
            free(key);
        }
    }
    if (name[0] == '\0')
        snprintf(name, sizeof(name), "SoapySDR");

    h = calloc(1, sizeof(*h));
    if (!h) {
        SoapySDRDevice_unmake(dev);
        return -1;
    }
    h->dev = dev;
    h->own_ppm = SoapySDRDevice_hasFrequencyCorrection(dev, SOAPY_SDR_RX,
                                                       SOAPY_RX_CHANNEL);
    find_gps(h);

    *out = device_profile_b210(name, serial[0] ? serial : NULL);

    s->backend = device_backend_soapy();
    s->handle = h;
    return 0;
}

static void soapy_close(struct device_session *s) {
    struct soapy_handle *h = s ? s->handle : NULL;
    if (!h)
        return;
    if (soapy_live(s)) {
        if (h->rx) {
            SoapySDRDevice_deactivateStream(h->dev, h->rx, 0, 0);
            SoapySDRDevice_closeStream(h->dev, h->rx);
        }
        SoapySDRDevice_unmake(h->dev);
    }
    free(h);
    s->handle = NULL;
}

/* The correction this file has to make itself: none when the driver does. */
static double tuning_ppm(const struct soapy_handle *h) {
    return h->own_ppm ? 0.0 : h->ppm;
}

/*
 * The oscillator is parked beside the span rather than in it, which
 * `device_oscillator_offset()` explains. SoapyUHD takes the distance as
 * OFFSET, and the frequency read back is the one received, not the
 * oscillator's. A driver that does not know the argument ignores it.
 */
static int soapy_set_frequency(struct device_session *s, hertz hz) {
    struct soapy_handle *h = soapy_live(s);
    SoapySDRKwargs args = { 0 };
    char offset[32];
    int result;

    if (!h)
        return -1;
    snprintf(offset, sizeof(offset), "%.0f",
             device_oscillator_offset(
                 SoapySDRDevice_getSampleRate(h->dev, SOAPY_SDR_RX,
                                              SOAPY_RX_CHANNEL),
                 SoapySDRDevice_getMasterClockRate(h->dev)));
    if (SoapySDRKwargs_set(&args, "OFFSET", offset) != 0)
        return -1;
    result = SoapySDRDevice_setFrequency(
        h->dev, SOAPY_SDR_RX, SOAPY_RX_CHANNEL,
        device_tuning_to_ask_for((double)hz, tuning_ppm(h)), &args);
    SoapySDRKwargs_clear(&args);
    if (result != 0)
        return -1;
    h->tuned_hz = hz;
    return 0;
}

static int soapy_frequency(struct device_session *s, hertz *out) {
    struct soapy_handle *h = soapy_live(s);
    double hz;
    if (!h || !out)
        return -1;
    hz = SoapySDRDevice_getFrequency(h->dev, SOAPY_SDR_RX, SOAPY_RX_CHANNEL);
    if (!(hz > 0.0))
        return -1;
    *out = hertz_of(device_tuning_landed_on(hz, tuning_ppm(h)));
    return 0;
}

/* The tuning is made again because where the oscillator is parked depends on
   the rate, and a new rate can change the converter's as well. */
static int soapy_set_sample_rate(struct device_session *s, uint32_t hz) {
    struct soapy_handle *h = soapy_live(s);
    double converter;

    if (!h)
        return -1;
    if (SoapySDRDevice_setSampleRate(h->dev, SOAPY_SDR_RX, SOAPY_RX_CHANNEL,
                                     (double)hz) != 0)
        return -1;
    converter = SoapySDRDevice_getMasterClockRate(h->dev);
    if (device_decimation_is_odd((double)hz, converter))
        fprintf(stderr, "%.3f MS/s is the converter's %.2f divided by an odd "
                "number: the edges of the span are weaker.\n", hz / 1e6,
                converter / 1e6);
    return h->tuned_hz ? soapy_set_frequency(s, h->tuned_hz) : 0;
}

static int soapy_sample_rate(struct device_session *s, uint32_t *out) {
    struct soapy_handle *h = soapy_live(s);
    double hz;
    if (!h || !out)
        return -1;
    hz = SoapySDRDevice_getSampleRate(h->dev, SOAPY_SDR_RX, SOAPY_RX_CHANNEL);
    if (!(hz > 0.0))
        return -1;
    *out = (uint32_t)(hz + 0.5);
    return 0;
}

/*
 * Frequency correction. SoapyUHD has none for a B210, so there it is made
 * here, in the frequency asked for: a correction accepted and not acted on
 * reads as applied, and each calibration then suggests a further one
 * (`web-visualization/34`).
 *
 * Changing it moves the tuning in force, as librtlsdr's does. The sample
 * clock runs off the same reference and is left alone: at the edge of a
 * 2 MHz span, 30 ppm of it is 30 Hz.
 */
static int soapy_set_ppm(struct device_session *s, double ppm) {
    struct soapy_handle *h = soapy_live(s);
    double old;
    if (!h)
        return -1;
    if (h->own_ppm) {
        if (SoapySDRDevice_setFrequencyCorrection(
                h->dev, SOAPY_SDR_RX, SOAPY_RX_CHANNEL, ppm) != 0)
            return -1;
        h->ppm = ppm;
        return 0;
    }
    old = h->ppm;
    h->ppm = ppm;
    if (h->tuned_hz && soapy_set_frequency(s, h->tuned_hz) < 0) {
        h->ppm = old;
        return -1;
    }
    return 0;
}

static int soapy_ppm(struct device_session *s, double *out) {
    struct soapy_handle *h = soapy_live(s);
    if (!h || !out)
        return -1;
    *out = h->ppm;
    return 0;
}

/*
 * Gain. `manual` 0 hands gain to the device's AGC; otherwise `value` is the
 * AD9361 gain-table index (GAIN_UNIT_INDEX), which SoapySDR takes as the
 * overall gain in its own units.
 */
static int soapy_set_gain(struct device_session *s, int manual, int value) {
    struct soapy_handle *h = soapy_live(s);
    if (!h)
        return -1;
    if (SoapySDRDevice_setGainMode(h->dev, SOAPY_SDR_RX, SOAPY_RX_CHANNEL,
                                   manual ? false : true) != 0) {
        /* A device with no AGC toggle is fine as long as we set manual gain. */
        if (!manual)
            return -1;
    }
    if (!manual)
        return 0;
    return SoapySDRDevice_setGain(h->dev, SOAPY_SDR_RX, SOAPY_RX_CHANNEL,
                                  (double)value) != 0 ? -1 : 0;
}

static int soapy_gain(struct device_session *s, int *out) {
    struct soapy_handle *h = soapy_live(s);
    if (!h || !out)
        return -1;
    *out = (int)(SoapySDRDevice_getGain(h->dev, SOAPY_SDR_RX,
                                        SOAPY_RX_CHANNEL) + 0.5);
    return 0;
}

/*
 * No analogue to `rtlsdr_reset_buffer()`. A retune's stale samples are handled
 * by `settle_seconds` (the sweep throws away blocks that arrive inside it), so
 * this is the same truthful no-op the capture and UHD backends give rather than
 * a stub.
 */
static int soapy_flush(struct device_session *s) {
    return soapy_live(s) ? 0 : -1;
}

/*
 * Stream until `stop` is called, handing fixed `block_bytes` blocks to `cb`.
 * SoapySDR's readStream is a pull that returns however many elements it has, so
 * -- like the capture backend -- we accumulate to a whole block before each
 * callback, which is what the rest of the program expects a block to be.
 *
 * CS16 is requested because `sdr_dsp_convert_iq()` decodes S16 and refuses
 * CF32. Overflows are UHD's `SOAPY_SDR_OVERFLOW`; the slot is overwriteable by
 * design (ADR-0002), so an overflow is dropped and streaming continues rather
 * than queued. The read timeout is short so `stop` is noticed promptly.
 */
static int stream_blocks(struct soapy_handle *h, device_block_fn cb, void *ctx,
                         uint32_t block_bytes) {
    uint8_t *block;
    size_t elems_per_block;
    int failed = 0;

    if (!cb || block_bytes == 0 || (block_bytes % 4) != 0)
        return -1;
    elems_per_block = block_bytes / 4;   /* S16 I/Q = 4 bytes per pair */

    if (!h->rx) {
        size_t chan = SOAPY_RX_CHANNEL;
        h->rx = SoapySDRDevice_setupStream(h->dev, SOAPY_SDR_RX, SOAPY_SDR_CS16,
                                           &chan, 1, NULL);
        if (!h->rx)
            return -1;
    }
    if (SoapySDRDevice_activateStream(h->dev, h->rx, 0, 0, 0) != 0)
        return -1;

    block = malloc(block_bytes);
    if (!block) {
        SoapySDRDevice_deactivateStream(h->dev, h->rx, 0, 0);
        return -1;
    }

    while (!failed && !stream_gate_stopping(&h->gate)) {
        size_t filled = 0;   /* pairs */
        int lost = 0;

        while (filled < elems_per_block && !stream_gate_stopping(&h->gate)) {
            void *buffs[1];
            int flags = 0;
            long long time_ns = 0;
            int n;

            buffs[0] = block + filled * 4;
            n = SoapySDRDevice_readStream(h->dev, h->rx, buffs,
                                          elems_per_block - filled, &flags,
                                          &time_ns, 100000);
            if (n > 0)
                filled += (size_t)n;
            else if (n == SOAPY_SDR_OVERFLOW)
                lost = 1;   /* keep the slot current; do not queue (ADR-0002) */
            else if (n == SOAPY_SDR_TIMEOUT)
                continue;
            else {
                failed = n;   /* a real error ends the stream */
                break;
            }
        }
        if (filled == 0)
            break;
        cb(ctx, block, (uint32_t)(filled * 4));
        /* After the block and not before: it is right up to the gap, and at a
           rate the bus cannot carry every block has one. */
        if (lost)
            cb(ctx, NULL, 0);
    }

    free(block);
    if (failed) {
        __atomic_store_n(&h->gone, 1, __ATOMIC_SEQ_CST);
        return failed;
    }
    SoapySDRDevice_deactivateStream(h->dev, h->rx, 0, 0);
    return 0;
}

static int soapy_stream(struct device_session *s, device_block_fn cb, void *ctx,
                        uint32_t block_bytes) {
    struct soapy_handle *h = soapy_live(s);
    int result;

    if (!h)
        return -1;
    stream_gate_open(&h->gate);
    result = stream_blocks(h, cb, ctx, block_bytes);
    stream_gate_close(&h->gate);
    return result;
}

static int soapy_stop(struct device_session *s) {
    struct soapy_handle *h = s ? s->handle : NULL;

    return h ? stream_gate_stop(&h->gate) : -1;
}

/* The one place that asks what the time is by this computer, and not how long
   something took: GPS says what it should be. */
static long long wall_ns(void) {
    struct timespec t;

    clock_gettime(CLOCK_REALTIME, &t);
    return t.tv_sec * 1000000000LL + t.tv_nsec;
}

/*
 * The clock source and the GPS. `gps_time` is not asked: it waits for the
 * next second to begin, which is up to half a second of the serve loop.
 */
static int soapy_clock_status(struct device_session *s,
                              struct device_clock *out) {
    struct soapy_handle *h = soapy_live(s);
    long long before;
    char *text;

    if (!h || !out)
        return -1;
    memset(out, 0, sizeof(*out));
    text = SoapySDRDevice_getClockSource(h->dev);
    if (text)
        snprintf(out->source, sizeof(out->source), "%s", text);
    free(text);
    out->external = out->source[0] && strcmp(out->source, "internal") != 0;
    if (!h->has_gps && !out->external)
        return -1;
    if (out->external) {
        text = SoapySDRDevice_readSensor(h->dev, "ref_locked");
        out->locked = text && strcmp(text, "true") == 0;
        free(text);
    }
    if (h->has_gps) {
        struct nmea_fix fix;

        out->has_gps = 1;
        text = SoapySDRDevice_readSensor(h->dev, "gps_gpgga");
        if (nmea_gga_fix(text, &fix) == 0) {
            out->gps_answered = 1;
            out->gps_fix = fix.quality > 0;
            out->gps_satellites = fix.satellites;
            out->gps_hdop = fix.hdop;
            nmea_gga_position(text, &out->position);
        }
        free(text);
        text = SoapySDRDevice_readSensor(h->dev, "gps_gprmc");
        out->gps_utc = nmea_rmc_utc(text);
        out->gps_utc_wall = wall_ns();
        if (out->gps_utc < 0)
            out->gps_utc = 0;
        free(text);
    }
    if (h->gps_pulse) {
        out->pulse_at = SoapySDRDevice_getHardwareTime(h->dev, "PPS");
        out->has_pulse = SoapySDRDevice_lastStatus() == 0;
        before = wall_ns();
        out->now_at = SoapySDRDevice_getHardwareTime(h->dev, "");
        out->has_now = SoapySDRDevice_lastStatus() == 0;
        out->now_wall = before + (wall_ns() - before) / 2;
    }
    return 0;
}

static const struct device_backend soapy_backend = {
    "soapy",
    soapy_open,
    soapy_close,
    soapy_set_frequency,
    soapy_frequency,
    soapy_set_sample_rate,
    soapy_sample_rate,
    soapy_set_ppm,
    soapy_ppm,
    soapy_set_gain,
    soapy_gain,
    soapy_flush,
    soapy_stream,
    soapy_stop,
    soapy_clock_status,
};

const struct device_backend *device_backend_soapy(void) {
    return &soapy_backend;
}

int device_backend_soapy_count(void) {
    size_t count = 0;
    SoapySDRKwargs *found;

    listen_to_drivers();
    found = SoapySDRDevice_enumerate(NULL, &count);
    if (found)
        SoapySDRKwargsList_clear(found, count);
    return (int)count;
}

/* Print the SoapySDR devices and what each advertises, indexed the way
   `--driver soapy --device N` selects them. Enumerating a UHD device loads its
   firmware, so this can take a moment. */
int device_backend_soapy_list(void) {
    size_t count = 0;
    SoapySDRKwargs *found;

    listen_to_drivers();
    found = SoapySDRDevice_enumerate(NULL, &count);

    if (!found || count == 0) {
        printf("No SoapySDR devices found.\n");
        if (found)
            SoapySDRKwargsList_clear(found, count);
        return 0;
    }
    printf("SoapySDR devices (use --driver soapy):\n");
    for (size_t i = 0; i < count; i++) {
        const char *label = SoapySDRKwargs_get(&found[i], "label");
        const char *driver = SoapySDRKwargs_get(&found[i], "driver");
        const char *serial = SoapySDRKwargs_get(&found[i], "serial");

        printf("%zu: %s\n", i, label ? label : "unknown");
        printf("   driver %s", driver ? driver : "unknown");
        if (serial && serial[0])
            printf("   serial %s", serial);
        printf("\n");
    }
    SoapySDRKwargsList_clear(found, count);
    return (int)count;
}

#else /* !HAVE_SOAPY */

/*
 * Without SoapySDR there is no backend, and saying so with NULL is what lets a
 * caller ask instead of testing a macro -- a binary built without it refuses a
 * `--device soapy` with a sentence rather than failing to link, and the refusal
 * lives in one place.
 */
const struct device_backend *device_backend_soapy(void) {
    return NULL;
}

int device_backend_soapy_count(void) {
    return 0;
}

/* Nothing to list, and nothing to say: a build without SoapySDR leaves
   `--list-devices` showing exactly the RTL devices it always has. */
int device_backend_soapy_list(void) {
    return 0;
}

#endif /* HAVE_SOAPY */
