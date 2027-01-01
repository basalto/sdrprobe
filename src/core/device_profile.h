#ifndef DEVICE_PROFILE_H
#define DEVICE_PROFILE_H

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

/*
 * What a receiver *is*, in the terms this program's numbers depend on.
 *
 * `.scratch/device-model/` is the spec. An RTL-SDR is the only receiver this
 * program has ever seen and a 12-bit device is coming, so the facts that do
 * not transfer between them have to be somewhere a check can construct without
 * a device and a capture can carry. This is that somewhere.
 *
 * It is **data, not a vtable**. Behaviour that genuinely differs -- start
 * streaming, retune, set gain -- gets function pointers when there is a second
 * backend to satisfy them (ticket 07) and not before; the repository's own
 * deletion test says an adapter with one implementation is a pass-through. The
 * data can land first because it is what the checks need.
 *
 * Almost every threshold in this program is *relative* -- a dB over a local
 * floor, a percentile, a fraction, Rayleigh's 0.5227 -- and transfers to any
 * device untouched. Only the short list below does not, which is why this is
 * a header and not a rewrite.
 *
 * No driver header, no GUI header, no `struct app`. A profile is a value: copy
 * it, pass it by pointer, keep one per source. **Nothing here is global** --
 * when a capture and a device are open at once they are two profiles, and that
 * is the case the whole spec exists for, because `testfiles/` is 8-bit and
 * must keep decoding on the day a 12-bit device is plugged in.
 */

/*
 * The discriminator. Nothing else in the program switches on which device this
 * is; a stage that needs to know something asks the profile for that thing.
 */
enum sample_format {
    SAMPLE_FORMAT_U8 = 0,  /* unsigned 8-bit interleaved, 127.5 = zero */
    SAMPLE_FORMAT_S16,     /* signed 16-bit little-endian interleaved */
    SAMPLE_FORMAT_CF32,    /* room for it; nothing produces one today */
};

/* How a device's gain is asked for. An RTL-SDR offers a discrete list its
   tuner supports; an AD9361 has a continuous range. */
enum gain_model {
    GAIN_MODEL_NONE = 0,
    GAIN_MODEL_LIST,
    GAIN_MODEL_RANGE,
};

/* Tenths are librtlsdr's unit and the one `applied_gain_tenths` already
   carries, so the list needs no conversion to reach the settings panel. */
enum gain_unit {
    GAIN_UNIT_TENTHS_DB = 0,
    GAIN_UNIT_DB,
    /*
     * A gain-table index, which is what an AD9361's receive chain actually
     * takes. UHD advertises `meta_range_t(0.0, 76.0, 1.0)` and looks like dB,
     * but `ad9361_device.cpp` casts the value to an int, clips it to 0..76 and
     * pokes it into a gain-table register -- and which of three tables is
     * loaded, chosen at 1300 MHz and 4000 MHz, decides what a step is worth.
     * Calling that dB on a panel would be a lie, so it has its own unit.
     * `docs/absolute-power-reference.md` has the source references.
     */
    GAIN_UNIT_INDEX,
};

#define DEVICE_NAME_MAX 48
/* An R820T offers 29 gains. The cap is generous and refused rather than
   silently truncated, because a list short by one entry is a settings panel
   missing a gain nobody can then select. */
#define DEVICE_GAIN_LIST_MAX 64

#define DEVICE_SERIAL_MAX 32

struct device_profile {
    char name[DEVICE_NAME_MAX];

    /*
     * The receiver's own identity, for keying a calibration to the crystal it
     * compensates rather than to whatever was plugged in last (ADR-0018).
     *
     * A USB serial when the device reports one, empty when it does not --
     * many RTL-SDR dongles ship with the same string or none, so this is
     * **not guaranteed unique** and a caller must treat an empty or duplicated
     * serial as "no identity" and fall back to an operator-assigned label.
     * The device *index* is never an identity: it changes with enumeration
     * order.
     */
    char serial[DEVICE_SERIAL_MAX];

    /*
     * The sample container, and the number dBFS is relative to.
     *
     * `full_scale` is carried rather than derived from `format`, and the
     * reason is measured: ticket 01's rescaled corpus is 8-bit data shifted
     * left by four, so its full scale is 127.5 * 16 = **2040.0**, while a real
     * 12-bit part rails at 2047.5. Both are SAMPLE_FORMAT_S16 and they are
     * different numbers. Only the source knows which, so only the source may
     * say. Normalising the corpus by 2047.5 agrees with none of the 256 byte
     * values.
     */
    enum sample_format format;
    float full_scale;
    unsigned bytes_per_pair;

    /*
     * What the front end can reach. `can_retune` is false for file playback,
     * which is not a limitation to work around -- a capture holds one tuning
     * and the code already refuses to move it.
     *
     * `tuner` is what decides the two bounds on an RTL-SDR: they are the
     * tuner's numbers and not the demodulator's, which is what this profile
     * got wrong for every device that was not an R820T.
     */
    int tuner;                  /* enum device_tuner; 0 is unknown */
    double tune_lower_hz;
    double tune_upper_hz;
    unsigned rate_min_hz;
    unsigned rate_max_hz;
    int can_retune;

    /* Seconds to wait after a retune before a measurement means anything.
       A sweep throws away every block that arrives inside it. */
    double settle_seconds;

    enum gain_model gain_model;
    enum gain_unit gain_unit;
    int gain_list[DEVICE_GAIN_LIST_MAX]; /* GAIN_MODEL_LIST */
    int gain_count;
    double gain_min;  /* GAIN_MODEL_RANGE */
    double gain_max;
    double gain_step;

    /*
     * Frequency correction, and whether it is worth measuring twice. A crystal
     * drifts and is calibrated per site; a TCXO barely does and a GPSDO does
     * not, which is what would make the whole calibration optional on a later
     * device rather than merely unused.
     */
    int has_ppm_correction;
    int ppm_drifts;

    /* The reference oscillator. Artifact detection is derived from it -- the
       14.4 MHz comb this receiver puts across UHF is its 28.8 MHz reference
       halved -- so a device with a different clock has different spurs, or
       none there. */
    double reference_clock_hz;
};

/*
 * The gain settings a device offers, as a flat list of options whichever model
 * it has.
 *
 * A discrete list and a continuous range are both **steppers** from a panel's
 * point of view -- the operator moves up or down one setting -- so the panel
 * needs one shape, not two. What differs is only what the steps are: a tuner's
 * own 29 values, or min..max by `gain_step`.
 */
static inline int device_gain_option_count(const struct device_profile *p) {
    if (!p)
        return 0;
    if (p->gain_model == GAIN_MODEL_LIST)
        return p->gain_count;
    if (p->gain_model == GAIN_MODEL_RANGE && p->gain_step > 0.0)
        return (int)((p->gain_max - p->gain_min) / p->gain_step) + 1;
    return 0;
}

/* The value of option `index`, in the profile's own `gain_unit`. Out of range
   gives the lowest setting rather than reading past anything. */
static inline int device_gain_option_value(const struct device_profile *p,
                                           int index) {
    int count = device_gain_option_count(p);
    if (!p || count <= 0)
        return 0;
    if (index < 0 || index >= count)
        index = 0;
    if (p->gain_model == GAIN_MODEL_LIST)
        return p->gain_list[index];
    return (int)(p->gain_min + (double)index * p->gain_step);
}

/*
 * One gain setting, written the way its unit means it.
 *
 * The unit is the profile's, so nothing converts: tenths stay tenths, dB stay
 * dB, and an index says it is an index rather than pretending to be decibels.
 */
static inline void device_gain_format(const struct device_profile *p, int value,
                                      char *out, size_t out_size) {
    if (!out || out_size == 0)
        return;
    if (!p) {
        snprintf(out, out_size, "%d", value);
        return;
    }
    switch (p->gain_unit) {
    case GAIN_UNIT_TENTHS_DB:
        snprintf(out, out_size, "%.1f dB", value / 10.0);
        break;
    case GAIN_UNIT_DB:
        snprintf(out, out_size, "%d dB", value);
        break;
    case GAIN_UNIT_INDEX:
    default:
        snprintf(out, out_size, "index %d", value);
        break;
    }
}

/*
 * The full scale a format implies, where it implies one.
 *
 * SAMPLE_FORMAT_S16 deliberately returns 0: there is no such thing as *the*
 * full scale of a 16-bit container, and a default here would have quietly
 * supplied 2047.5 to ticket 01's corpus, which is wrong for it. A caller that
 * gets 0 has to go and find out, which is the correct outcome.
 */
static inline float device_default_full_scale(enum sample_format format) {
    switch (format) {
    case SAMPLE_FORMAT_U8:
        return 127.5f;
    case SAMPLE_FORMAT_CF32:
        return 1.0f;
    case SAMPLE_FORMAT_S16:
    default:
        return 0.0f;
    }
}

/*
 * The count that means zero signal in a given container.
 *
 * An unsigned format is offset so that mid-scale is zero, and for 8-bit that
 * offset is 127.5 -- which is also its full scale, and not by coincidence: a
 * centred unsigned format's largest deviation from mid-scale is mid-scale. A
 * signed format is already centred and its offset is 0.
 *
 * This lives beside the format rather than in the converter so that the one
 * place that knows what a container *is* also knows where its zero sits.
 */
static inline float device_format_zero_offset(enum sample_format format) {
    switch (format) {
    case SAMPLE_FORMAT_U8:
        return 127.5f;
    case SAMPLE_FORMAT_S16:
    case SAMPLE_FORMAT_CF32:
    default:
        return 0.0f;
    }
}

/* Bytes one I/Q pair occupies in a given container. */
static inline unsigned device_format_bytes_per_pair(enum sample_format format) {
    switch (format) {
    case SAMPLE_FORMAT_U8:
        return 2;
    case SAMPLE_FORMAT_S16:
        return 4;
    case SAMPLE_FORMAT_CF32:
        return 8;
    default:
        return 0;
    }
}

/*
 * The largest magnitude a pair can have: both components at the rail, so
 * `full_scale * sqrt(2)`.
 *
 * This was `PHYSICAL_MAGNITUDE_MAX 180.31223f` in acquisition.h -- 127.5 root
 * two, written out, next to a block size and a scatter history depth. It is a
 * fact about the container rather than about the display, and on a 12-bit part
 * it is 2896.3.
 */
static inline float device_magnitude_max(const struct device_profile *p) {
    if (!p)
        return 0.0f;
    /* sqrtf would want math.h in a header that otherwise needs nothing. */
    return p->full_scale * 1.41421356237f;
}

/*
 * Pairs in a block of this many bytes.
 *
 * This is the arithmetic ticket 04 exists for: `byte_count / 2` means bytes per
 * pair and says nothing about the block, so on a four-byte format it returns
 * twice the truth with nothing erroring.
 *
 * Ticket 09 then went further and made the **pair count** the invariant, so
 * acquisition asks `device_block_bytes()` instead and every block is the same
 * amount of signal on every device. This direction is still what a reader with
 * a byte count in hand needs -- a file's length, a recording's size.
 */
static inline size_t device_pairs_per_block(const struct device_profile *p,
                                            size_t block_bytes) {
    if (!p || p->bytes_per_pair == 0)
        return 0;
    return block_bytes / p->bytes_per_pair;
}

/* Seconds of signal a block holds. The other half of the same trap: 65.5 ms
   at two bytes a pair is 32.8 at four, for the same block and the same rate. */
static inline double device_block_seconds(const struct device_profile *p,
                                          size_t block_bytes, double rate_hz) {
    if (!p || rate_hz <= 0.0)
        return 0.0;
    return (double)device_pairs_per_block(p, block_bytes) / rate_hz;
}

/*
 * Bytes a block of `pairs` pairs occupies on this device.
 *
 * The inverse of `device_pairs_per_block`, and the one acquisition actually
 * needs: `.scratch/device-model/issues/09-*` made the **pair count** the
 * invariant, so a block is always the same amount of signal and the byte count
 * is what varies with the container.
 */
static inline size_t device_block_bytes(const struct device_profile *p,
                                        size_t pairs) {
    if (!p)
        return 0;
    return pairs * p->bytes_per_pair;
}

/*
 * Whether a profile describes something coherent. Not a substitute for knowing
 * the device -- it cannot tell 2040 from 2047.5 -- but it catches the
 * inconsistencies a hand-filled struct produces: a format that disagrees with
 * its own bytes per pair, a full scale of zero, a range the wrong way round, a
 * gain model with nothing in it.
 */
static inline int device_profile_valid(const struct device_profile *p) {
    if (!p)
        return 0;
    if (p->bytes_per_pair != device_format_bytes_per_pair(p->format))
        return 0;
    if (!(p->full_scale > 0.0f))
        return 0;
    if (p->tune_lower_hz > p->tune_upper_hz)
        return 0;
    if (p->rate_min_hz > p->rate_max_hz)
        return 0;
    if (p->settle_seconds < 0.0)
        return 0;
    if (p->gain_model == GAIN_MODEL_LIST &&
        (p->gain_count <= 0 || p->gain_count > DEVICE_GAIN_LIST_MAX))
        return 0;
    if (p->gain_model == GAIN_MODEL_RANGE && !(p->gain_max > p->gain_min))
        return 0;
    return 1;
}

/* Copy a name in without trusting its length. */
static inline void device_profile_set_name(struct device_profile *p,
                                           const char *name) {
    if (!p)
        return;
    /*
     * An explicit bounded copy rather than strncpy or snprintf. Truncation is
     * the intended behaviour here, and both of those make the compiler say so
     * -- strncpy under -Wstringop-truncation when the source is exactly the
     * field's length, snprintf under -Wformat-truncation when it can see the
     * length statically, which the check does. This says the same thing with
     * nothing to warn about.
     */
    size_t n = name ? strlen(name) : 0;
    if (n > DEVICE_NAME_MAX - 1)
        n = DEVICE_NAME_MAX - 1;
    if (n)
        memcpy(p->name, name, n);
    p->name[n] = '\0';
}

/*
 * The gain list a tuner reports. Refused rather than truncated: a list short
 * by one is a gain the settings panel can never select, and nothing downstream
 * would say so. Returns 0 on success, negative if it does not fit.
 */
static inline int device_profile_set_gain_list(struct device_profile *p,
                                               const int *gains, int count) {
    if (!p || !gains || count <= 0 || count > DEVICE_GAIN_LIST_MAX)
        return -1;
    for (int i = 0; i < count; i++)
        p->gain_list[i] = gains[i];
    p->gain_count = count;
    p->gain_model = GAIN_MODEL_LIST;
    p->gain_unit = GAIN_UNIT_TENTHS_DB;
    return 0;
}

/*
 * Which tuner is in front of the demodulator.
 *
 * **The reach belongs to the tuner, not to the RTL2832**, and this profile
 * carried an R820T's 24-1766 MHz under the RTL-SDR's name until a second
 * dongle was plugged in and recorded at 1900 and 2100 MHz while refusing
 * 40 MHz (`docs/two-receivers-compared.md`,
 * `.scratch/device-model/issues/14-*`). librtlsdr reports the part, so
 * nothing has to be assumed.
 */
enum device_tuner {
    DEVICE_TUNER_UNKNOWN = 0,
    DEVICE_TUNER_E4000,
    DEVICE_TUNER_FC0012,
    DEVICE_TUNER_FC0013,
    DEVICE_TUNER_FC2580,
    DEVICE_TUNER_R820T,
    DEVICE_TUNER_R828D
};

/*
 * What that tuner can reach, or 0 and 0 for one nobody has measured.
 *
 * **Zero is a refusal and not a default**, the same shape
 * `device_default_full_scale()` takes for S16: a caller handed an unknown
 * tuner has to go and find out, where a default would quietly supply one
 * part's numbers for another -- which is the exact fault this exists to fix.
 *
 * Two of these have holes their reach cannot express. The E4000 does not lock
 * between about 1107 and 1246 MHz, and an FC2580 covers 146-308 and 438-924
 * with nothing between; a low and a high cannot say so, exactly as
 * `rate_min_hz`/`rate_max_hz` cannot say that librtlsdr's rates have a gap.
 * Two axes and three devices now, where `issues/02-*` refused a
 * representation for one -- and the E4000 at least *refuses* a tuning inside
 * its gap rather than returning success, which is more than the R820T does
 * out of range.
 */
static inline void device_tuner_reach(enum device_tuner tuner,
                                      double *lower_hz, double *upper_hz) {
    double lo = 0.0, hi = 0.0;

    switch (tuner) {
    case DEVICE_TUNER_R820T:
    case DEVICE_TUNER_R828D:
        lo = 24000000.0;   hi = 1766000000.0; break;
    case DEVICE_TUNER_E4000:
        lo = 52000000.0;   hi = 2212000000.0; break;
    case DEVICE_TUNER_FC0012:
        lo = 22000000.0;   hi =  948000000.0; break;
    case DEVICE_TUNER_FC0013:
        lo = 22000000.0;   hi = 1100000000.0; break;
    case DEVICE_TUNER_FC2580:
        lo = 146000000.0;  hi =  924000000.0; break;
    case DEVICE_TUNER_UNKNOWN:
    default:
        break;
    }
    if (lower_hz) *lower_hz = lo;
    if (upper_hz) *upper_hz = hi;
}

/*
 * Today's receiver, with today's constants.
 *
 * Every number here is already compiled into the program somewhere else, and
 * `check-device-profile` pins each against its original so the two cannot
 * drift apart while both exist. Tickets 03 to 06 delete the originals one area
 * at a time.
 *
 * `gains` is what the tuner reported, in tenths of a dB, or NULL when it has
 * not been asked yet -- the profile then carries no gain model rather than an
 * invented one.
 */
static inline struct device_profile device_profile_rtlsdr(const char *name,
                                                          enum device_tuner tuner,
                                                          const int *gains,
                                                          int gain_count) {
    struct device_profile p;
    memset(&p, 0, sizeof(p));

    device_profile_set_name(&p, name ? name : "RTL-SDR");

    p.format = SAMPLE_FORMAT_U8;
    p.full_scale = device_default_full_scale(SAMPLE_FORMAT_U8); /* 127.5 */
    p.bytes_per_pair = device_format_bytes_per_pair(SAMPLE_FORMAT_U8);

    /* SURVEY_TUNER_LOWER_HZ / SURVEY_TUNER_UPPER_HZ (survey_bands.h) are an
       R820T's, which is what this used to hardcode for every tuner.
       check-survey-bands asserts the reach in both directions, and does it
       against more than one profile because one device's numbers pass while
       offering half of one band list and missing half of another. */
    p.tuner = (int)tuner;
    device_tuner_reach(tuner, &p.tune_lower_hz, &p.tune_upper_hz);

    /*
     * librtlsdr's rates. **The real device has a hole in this range** --
     * 225001-300000 and 900001-3200000 Hz, with nothing between -- and this
     * pair of fields cannot say so. Nothing here tunes into the gap: 2.0,
     * 2.048 and 1.92 MS/s are all in the upper span. Left as a known
     * limitation rather than a representation invented for one device;
     * ticket 07 is where a second backend would force the question.
     */
    p.rate_min_hz = 225001;
    p.rate_max_hz = 3200000;
    p.can_retune = 1;

    /* SURVEY_SETTLE_SECONDS (survey_sweep.h). */
    p.settle_seconds = 0.10;

    if (gains && gain_count > 0)
        device_profile_set_gain_list(&p, gains, gain_count);

    /* A crystal, so it drifts, so ppm is measured per site. */
    p.has_ppm_correction = 1;
    p.ppm_drifts = 1;
    /* RECEIVER_REFERENCE_HZ (survey_suspect.h); the comb is this halved. */
    p.reference_clock_hz = 28800000.0;

    return p;
}

/*
 * A capture on disk.
 *
 * `full_scale` is an argument and has no default, for the reason
 * `device_default_full_scale` returns 0 for S16: the sidecar's `full_scale`
 * field is the only thing that knows, and `scripts/rescale_capture.c` already
 * writes it.
 *
 * `can_retune` is false and the tuning range is the single frequency the
 * capture was taken at -- not zero, and not the tuner's range. A capture is at
 * one place on the band and that is a fact about it, not a missing capability.
 * There is no gain model: whatever gain was applied is baked into the samples
 * and cannot now be changed.
 */
static inline struct device_profile
device_profile_capture(const char *name, enum sample_format format,
                       float full_scale, double centre_hz, unsigned rate_hz) {
    struct device_profile p;
    memset(&p, 0, sizeof(p));

    device_profile_set_name(&p, name ? name : "capture");

    p.format = format;
    p.full_scale = full_scale;
    p.bytes_per_pair = device_format_bytes_per_pair(format);

    p.tune_lower_hz = centre_hz;
    p.tune_upper_hz = centre_hz;
    p.rate_min_hz = rate_hz;
    p.rate_max_hz = rate_hz;
    p.can_retune = 0;

    /* Nothing to settle: no tuner moved and none can. */
    p.settle_seconds = 0.0;
    p.gain_model = GAIN_MODEL_NONE;

    /*
     * No ppm correction, and this is the interesting one. A capture's samples
     * already carry whatever error the receiver had when it was recorded, so
     * there is nothing left to correct -- and no reference clock, so nothing
     * downstream may claim a comb belongs to this source. Whichever device
     * recorded it had one; the file does not.
     */
    p.has_ppm_correction = 0;
    p.ppm_drifts = 0;
    p.reference_clock_hz = 0.0;

    return p;
}

/*
 * A USRP B210 (AD9361 + FPGA) reached through SoapySDR/UHD.
 *
 * This is emphatically **not** the RTL's profile, and every number here is
 * why `device_profile` is data a source fills in rather than a constant
 * (ticket 07, `docs/absolute-power-reference.md`):
 *
 *   - **SAMPLE_FORMAT_S16.** The backend asks SoapySDR for `CS16`, which the
 *     one byte-to-float seam (`sdr_dsp_convert_iq`) already decodes; `CF32`
 *     would be fewer conversions but that seam refuses it.
 *   - **full_scale is provisional.** UHD scales its `sc16` CPU format to the
 *     int16 rail, so 32767.5 keeps dBFS self-consistent on this receiver --
 *     but RSRP-in-dBm and any cross-device power claim need the absolute
 *     reference this board does not ship (`.scratch/device-model/issues/06,08`).
 *     It is a number dBFS is relative to, not a calibrated one.
 *   - **GAIN_MODEL_RANGE in GAIN_UNIT_INDEX 0..76**, because an AD9361's
 *     receive gain is a gain-table index UHD advertises as `meta_range_t(0,76,1)`
 *     (see the GAIN_UNIT_INDEX note above), not a decibel.
 *   - **reference_clock_hz, ppm_drifts and settle_seconds are provisional.**
 *     A genuine B210 clocks from a 40 MHz TCXO; this clone's GPSDO slot is
 *     removed and no TCXO figure is published, so its drift and its spur comb
 *     are unverified and must be measured on air (ticket 07/08) rather than
 *     trusted. `ppm_drifts` is left 1 so the calibration path stays enabled.
 *
 * Reach (50-6000 MHz, up to ~61.44 MS/s) is the device's own; a backend may
 * narrow it from what SoapySDR reports. `serial` is the UHD EEPROM serial,
 * which `.scratch/device-model/issues/07-*` warns can be shared across a batch.
 */
static inline struct device_profile device_profile_b210(const char *name,
                                                        const char *serial) {
    struct device_profile p;
    memset(&p, 0, sizeof(p));

    device_profile_set_name(&p, name ? name : "USRP B210");
    if (serial) {
        size_t n = strlen(serial);
        if (n > DEVICE_SERIAL_MAX - 1)
            n = DEVICE_SERIAL_MAX - 1;
        if (n)
            memcpy(p.serial, serial, n);
        p.serial[n] = '\0';
    }

    p.format = SAMPLE_FORMAT_S16;
    p.full_scale = 32767.5f;   /* provisional; see the header comment */
    p.bytes_per_pair = device_format_bytes_per_pair(SAMPLE_FORMAT_S16);

    p.tuner = (int)DEVICE_TUNER_UNKNOWN;  /* not an RTL tuner */
    p.tune_lower_hz = 50000000.0;
    p.tune_upper_hz = 6000000000.0;
    p.rate_min_hz = 200000;
    p.rate_max_hz = 61440000;
    p.can_retune = 1;

    p.settle_seconds = 0.10;   /* provisional; measure on air */

    p.gain_model = GAIN_MODEL_RANGE;
    p.gain_unit = GAIN_UNIT_INDEX;
    p.gain_min = 0.0;
    p.gain_max = 76.0;
    p.gain_step = 1.0;

    p.has_ppm_correction = 1;
    p.ppm_drifts = 1;          /* provisional; unverified for this board */
    p.reference_clock_hz = 40000000.0;  /* B210 TCXO; clone unverified */

    return p;
}

/*
 * A PPM correction for a device whose driver has no such control: what to ask
 * it for so that it lands on `hz`, and what a frequency it reports means.
 *
 * `ppm` is this program's correction, positive for a reference that runs
 * fast. A device asked for F lands on F * (1 + ppm / 1e6), so it is asked for
 * less. The pair are inverses, because everything above a backend deals in
 * the frequency wanted and never in the one asked for.
 */
static inline double device_tuning_to_ask_for(double hz, double ppm) {
    return hz / (1.0 + ppm / 1e6);
}
static inline double device_tuning_landed_on(double asked_hz, double ppm) {
    return asked_hz * (1.0 + ppm / 1e6);
}

/*
 * How far from the wanted frequency to park a direct-conversion tuner's
 * oscillator, with the device shifting digitally by the difference.
 *
 * Such a tuner is noisy around its own oscillator. On the B210 that is not
 * the DC offset, which its chip already removes: it is low-frequency noise
 * tens of kilohertz wide, 7 dB over the floor at 100 MHz and 17 to 23 at
 * 3.6 GHz, so no DC filter reaches it and a survey listed one candidate per
 * step. One sample rate away puts it half a span outside what is received.
 *
 * 0 when there is no room: the shifted span has to stay inside the middle
 * 80% of what the converter sees, whose edges roll off.
 */
#define DEVICE_CONVERTER_USABLE 0.8
static inline double device_oscillator_offset(double sample_rate_hz,
                                              double converter_rate_hz) {
    if (!(sample_rate_hz > 0.0) ||
        sample_rate_hz * 1.5 >
            converter_rate_hz * DEVICE_CONVERTER_USABLE / 2.0)
        return 0.0;
    return sample_rate_hz;
}

/*
 * Whether a device that divides its converter's rate down divides it by an odd
 * number, which leaves out its half-band filters: the edges of what is received
 * are then weaker, and more of what is beside it folds in. Not at a division
 * by one, which has nothing to filter.
 */
static inline int device_decimation_is_odd(double sample_rate_hz,
                                           double converter_rate_hz) {
    long by;

    if (!(sample_rate_hz > 0.0) || !(converter_rate_hz > 0.0))
        return 0;
    by = lround(converter_rate_hz / sample_rate_hz);
    return by > 1 && by % 2;
}

/*
 * librtlsdr takes a whole number and applies it to the tuning and the sample
 * clock alike. It is given that much, and the rest is made in the tuning.
 */
static inline int device_ppm_whole(double ppm) {
    return (int)lround(ppm);
}
static inline double device_ppm_rest(double ppm) {
    return ppm - (double)device_ppm_whole(ppm);
}

#endif /* DEVICE_PROFILE_H */
