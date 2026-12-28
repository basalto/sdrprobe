#include "check.h"

#include "tech/fm_dsp.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * The FM front end: the discriminator, and the pilot the whole chain hangs
 * from.
 *
 * A word on what these checks are worth, because the register in
 * .claude/skills/dsp-validation says to say it. A synthesised multiplex
 * modulated onto a carrier and then discriminated is a round trip, and a round
 * trip agrees with itself whatever convention both halves share. What saves
 * most of this from that objection is that the quantity under test is not a
 * convention: 19000 Hz is a fact about a broadcast transmitter, and a loop
 * that reports 19000.0 on a real capture is being checked against the world.
 * That measurement is in check-pipelines against a capture; here it is
 * against a signal built to be 19 kHz, which catches the arithmetic and not a
 * shared misunderstanding.
 *
 * The conventions that a round trip genuinely cannot check -- biphase
 * polarity, the sense of the differential encoding -- are downstream of this
 * file and are flagged where they arrive.
 */

/*
 * 400 kHz rather than the capture's 2.048 MS/s.
 *
 * The synthetic multiplex needs to be long enough in *seconds*, not samples:
 * the reported frequency is averaged over 100 ms, so a buffer that holds
 * 128 ms of signal reads it a third of the way through its own convergence --
 * which is what "40 ppm measured as 30" turned out to be, an honest estimator
 * being asked too early. 400 kHz gives 0.65 s in the same array, six time
 * constants, and still clears FM_MIN_SAMPLE_RATE with room for the deviation
 * (75 kHz at 400 kHz is 1.2 radians a sample, nowhere near the wrap).
 *
 * The capture rate is exercised where it matters, against a real capture.
 */
#define RATE 400000.0
#define SAMPLES 262144

static float mpx[SAMPLES];
static float iq_i[SAMPLES];
static float iq_q[SAMPLES];
static float out[SAMPLES];

/* A deterministic noise source: a check that is only usually green is worse
   than no check, so nothing here uses rand(). */
static unsigned long seed = 0x2545F491UL;
static double noise(void) {
    seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
    return (double)((seed >> 33) % 20001) / 10000.0 - 1.0;
}

/*
 * Build a broadcast multiplex and put it on a carrier.
 *
 * `pilot_hz` is the pilot as *this receiver counts it*, which is how a sample
 * clock error is expressed: a receiver 30 ppm fast counts a 19000 Hz pilot as
 * 19000.57 Hz, and nothing about the transmitter changed.
 */
static void build(double pilot_hz, double pilot_level, double audio_level,
                  double noise_level) {
    double deviation = 75000.0;      /* the broadcast maximum */
    double phase = 0.0;

    for (int n = 0; n < SAMPLES; n++) {
        double t = (double)n / RATE;
        double m = pilot_level * cos(2.0 * M_PI * pilot_hz * t);
        /* Something in the audio band, and something where the stereo
           difference signal lives, so the loop has to reject both. */
        m += audio_level * sin(2.0 * M_PI * 997.0 * t);
        m += audio_level * 0.5 * sin(2.0 * M_PI * 5000.0 * t);
        m += audio_level * 0.3 * cos(2.0 * M_PI * 38000.0 * t + 0.4);
        m += noise_level * noise();
        mpx[n] = (float)m;

        phase += 2.0 * M_PI * deviation * m / RATE;
        iq_i[n] = (float)cos(phase);
        iq_q[n] = (float)sin(phase);
    }
}

static void test_the_discriminator(void) {
    /* A carrier offset by a constant turns by a constant angle every sample:
       2*pi*f/rate. This is the discriminator's whole contract. */
    double offset = 100000.0;
    double expect = 2.0 * M_PI * offset / RATE;
    size_t n;

    for (int i = 0; i < 4096; i++) {
        double t = (double)i / RATE;
        iq_i[i] = (float)cos(2.0 * M_PI * offset * t);
        iq_q[i] = (float)sin(2.0 * M_PI * offset * t);
    }
    n = fm_discriminate_f(iq_i, iq_q, 4096, out, SAMPLES);
    check_size("one sample out per pair after the first", n, 4095);
    check_close("a constant offset turns a constant angle", out[100], expect,
                1e-6);
    check_close("and still does much later", out[4000], expect, 1e-6);

    /* A negative offset turns the other way. A discriminator that lost the
       sign would put the multiplex upside down and every symbol after it. */
    for (int i = 0; i < 4096; i++) {
        double t = (double)i / RATE;
        iq_i[i] = (float)cos(-2.0 * M_PI * offset * t);
        iq_q[i] = (float)sin(-2.0 * M_PI * offset * t);
    }
    fm_discriminate_f(iq_i, iq_q, 4096, out, SAMPLES);
    check_close("a negative offset turns the other way", out[100], -expect,
                1e-6);

    /* Zero offset is zero, not a wrap to +-pi. */
    for (int i = 0; i < 256; i++) { iq_i[i] = 1.0f; iq_q[i] = 0.0f; }
    fm_discriminate_f(iq_i, iq_q, 256, out, SAMPLES);
    check_close("an unmodulated carrier turns nowhere", out[10], 0.0, 1e-9);
}

static void test_the_byte_path_matches(void) {
    /*
     * The two entry points must agree. They are separate loops -- one takes
     * the receiver's bytes, one takes floats a check can build -- and a
     * difference between them would mean every check here was testing a path
     * no capture ever travels.
     */
    static uint8_t bytes[8192];
    static float from_bytes[4096];
    double offset = 60000.0;
    size_t a, b;

    for (int i = 0; i < 4096; i++) {
        double t = (double)i / RATE;
        double ci = cos(2.0 * M_PI * offset * t) * 100.0;
        double cq = sin(2.0 * M_PI * offset * t) * 100.0;
        bytes[2 * i] = (uint8_t)lround(ci + 127.5);
        bytes[2 * i + 1] = (uint8_t)lround(cq + 127.5);
        iq_i[i] = (float)((double)bytes[2 * i] - 127.5);
        iq_q[i] = (float)((double)bytes[2 * i + 1] - 127.5);
    }
    a = fm_discriminate(bytes, 4096, from_bytes, 4096);
    b = fm_discriminate_f(iq_i, iq_q, 4096, out, SAMPLES);
    check_size("both paths yield the same count", a, b);
    {
        double worst = 0.0;
        for (size_t i = 0; i < a; i++) {
            double d = fabs((double)from_bytes[i] - (double)out[i]);
            if (d > worst)
                worst = d;
        }
        check_close("and the same angles", worst, 0.0, 1e-6);
    }
}

static void test_the_pilot_locks(void) {
    struct fm_pilot pilot;
    size_t n;

    build(FM_PILOT_HZ, 0.10, 0.30, 0.0);
    n = fm_discriminate_f(iq_i, iq_q, SAMPLES, out, SAMPLES);
    check_true("the multiplex came back", n > 100000);

    fm_pilot_init(&pilot, RATE);
    check_true("nothing is locked before anything is fed",
               !fm_pilot_locked(&pilot));
    for (size_t i = 0; i < n; i++)
        fm_pilot_feed(&pilot, out[i]);

    check_true("a pilot under audio locks", fm_pilot_locked(&pilot));
    /* The number, not the lock: a loop that locks to the wrong tone reports a
       wrong frequency and everything downstream is built on it. */
    check_close("at 19 kHz", fm_pilot_hz(&pilot), FM_PILOT_HZ, 0.5);
    check_close("with nothing to say about this receiver",
                fm_pilot_ppm(&pilot), 0.0, 30.0);
}

/*
 * What the pilot says about the sample clock, and how well.
 *
 * A sweep rather than one offset, because one offset cannot tell an estimator
 * from a constant. The tolerance is measured rather than hoped for: across
 * -60 to +60 ppm and audio from a third to twice the pilot, the error runs
 * about -6 to +10 ppm, and it is the loud-audio cases that are worst -- the
 * audio pulls a loop that has to stay wide enough to track. Twelve is that
 * measurement with a little room, and it is deliberately not tighter: a
 * tolerance below what the thing can actually do is a check that fails on a
 * Tuesday for no reason anyone can find.
 *
 * Two ppm now, where it was ten. A resonator in front of the loop took the
 * stereo subcarrier out of the correlator's way; before it, the same sweep
 * with a 38 kHz subcarrier present ran from -24 to +21, and under loud audio
 * reached +33. That is the bias that made this receiver look like it had two
 * different crystals.
 *
 * It is still not a calibration reference, and no amount of estimator
 * accuracy will make it one: a broadcast pilot is held to +-2 Hz, which at
 * 19 kHz is +-105 ppm, and five stations measured here spread over 59. The
 * note in fm_dsp.c has the numbers.
 */
static void test_the_pilot_measures_the_sample_clock(void) {
    static const double offsets[] = { -60.0, -20.0, 0.0, 20.0, 60.0 };
    static const double audio[] = { 0.10, 0.30, 0.60 };

    for (unsigned o = 0; o < sizeof(offsets) / sizeof(offsets[0]); o++)
    for (unsigned a = 0; a < sizeof(audio) / sizeof(audio[0]); a++) {
        struct fm_pilot pilot;
        double truth = FM_PILOT_HZ * (1.0 + offsets[o] * 1e-6);
        double got;
        size_t n;

        build(truth, 0.10, audio[a], 0.0);
        n = fm_discriminate_f(iq_i, iq_q, SAMPLES, out, SAMPLES);
        fm_pilot_init(&pilot, RATE);
        for (size_t i = 0; i < n; i++)
            fm_pilot_feed(&pilot, out[i]);

        check_msg(fm_pilot_locked(&pilot),
                  "%+.0f ppm under audio %.2f: no lock\n", offsets[o],
                  audio[a]);
        got = fm_pilot_ppm(&pilot);
        check_msg(fabs(got - offsets[o]) <= 4.0,
                  "%+.0f ppm under audio %.2f: measured %+.2f\n", offsets[o],
                  audio[a], got);
        /* And the frequency it came from, in hertz, since that is what the
           subcarrier is three times of. */
        check_msg(fabs(fm_pilot_hz(&pilot) - truth) <= 0.25,
                  "%+.0f ppm under audio %.2f: %.3f Hz, not %.3f\n",
                  offsets[o], audio[a], fm_pilot_hz(&pilot), truth);
    }
}

static void test_it_does_not_lock_to_nothing(void) {
    struct fm_pilot pilot;
    size_t n;

    /* Noise with no pilot in it at all. A lock here would mean every silent
       band reports a station. */
    build(FM_PILOT_HZ, 0.0, 0.30, 0.60);
    n = fm_discriminate_f(iq_i, iq_q, SAMPLES, out, SAMPLES);
    fm_pilot_init(&pilot, RATE);
    for (size_t i = 0; i < n; i++)
        fm_pilot_feed(&pilot, out[i]);
    check_true("no pilot, no lock", !fm_pilot_locked(&pilot));

    /* And a real pilot is not called locked before the loop has settled. */
    build(FM_PILOT_HZ, 0.10, 0.30, 0.0);
    n = fm_discriminate_f(iq_i, iq_q, SAMPLES, out, SAMPLES);
    fm_pilot_init(&pilot, RATE);
    for (size_t i = 0; i < 200 && i < n; i++)
        fm_pilot_feed(&pilot, out[i]);
    check_true("nor before the loop has settled", !fm_pilot_locked(&pilot));
}

/*
 * The phase, which is the reason the loop is coherent at all.
 *
 * The amplitude would be enough to say a pilot is there. What the subcarrier
 * needs is where it is, because 57 kHz is three times this phase -- so a loop
 * that reported the right frequency and a phase drifting against the input
 * would pass every check above and hand the RDS mixer a rotating carrier.
 */
static void test_the_phase_tracks(void) {
    struct fm_pilot pilot;
    size_t n;
    double worst = 0.0;

    build(FM_PILOT_HZ, 0.10, 0.20, 0.0);
    n = fm_discriminate_f(iq_i, iq_q, SAMPLES, out, SAMPLES);
    fm_pilot_init(&pilot, RATE);
    for (size_t i = 0; i < n; i++) {
        double used = fm_pilot_feed(&pilot, out[i]);
        /* Past the transient, the loop's phase must stay locked to the
           pilot's own. Compare against the phase the signal was built with,
           allowing the constant offset a PLL is entitled to. */
        if (i > n / 2) {
            double truth = 2.0 * M_PI * FM_PILOT_HZ * (double)(i + 1) / RATE;
            double d = fmod(used - truth, 2.0 * M_PI);
            static double reference = 1e9;
            if (reference > 1e8)
                reference = d;
            d -= reference;
            while (d > M_PI) d -= 2.0 * M_PI;
            while (d < -M_PI) d += 2.0 * M_PI;
            if (fabs(d) > worst)
                worst = fabs(d);
        }
    }
    check_true("the loop is locked at the end", fm_pilot_locked(&pilot));
    check_msg(worst < 0.15, "the phase wandered %.3f rad against the pilot\n",
              worst);
}

/*
 * The loop's phase error is the angle of its two correlator arms, and
 * fm_pilot_step() works that out without an arctangent. This is the
 * arctangent, over what the loop can be fed: a station, a station in noise,
 * and noise alone, where it is never pulled in and the phase goes everywhere.
 */
static void test_the_phase_error_is_the_arms_angle(void) {
    static const double pilot_level[3] = { 0.10, 0.10, 0.0 };
    static const double noise_level[3] = { 0.0, 0.5, 1.0 };
    double worst = 0.0;
    size_t positive = 0, negative = 0;

    for (int c = 0; c < 3; c++) {
        struct fm_pilot pilot;
        size_t n;

        build(FM_PILOT_HZ, pilot_level[c], 0.20, noise_level[c]);
        n = fm_discriminate_f(iq_i, iq_q, SAMPLES, out, SAMPLES);
        fm_pilot_init(&pilot, RATE);
        for (size_t k = 0; k < n; k++) {
            double used = pilot.phase, expect, d;
            float sample;

            fm_pilot_feed(&pilot, out[k]);
            sample = (float)pilot.band[0];     /* past the resonator */
            if (sample == 0.0f)
                continue;
            expect = atan2(-sample * sin(used), sample * cos(used));
            d = fabs(pilot.error - expect);
            if (d > M_PI)                      /* -pi and pi are one angle */
                d = fabs(d - 2.0 * M_PI);
            if (d > worst)
                worst = d;
            if (sample > 0.0f)
                positive++;
            else
                negative++;
        }
    }
    check_msg(worst < 1e-12, "the phase error is %.3g rad from the arctangent\n",
              worst);
    check_true("samples of both signs were compared",
               positive > SAMPLES && negative > SAMPLES);
}

static void test_it_refuses_nonsense(void) {
    struct fm_pilot pilot;

    check_size("no input, no output", fm_discriminate(NULL, 100, out, SAMPLES),
               0);
    check_size("nor one lone pair",
               fm_discriminate_f(iq_i, iq_q, 1, out, SAMPLES), 0);
    check_size("and it stops at the room it was given",
               fm_discriminate_f(iq_i, iq_q, 4096, out, 10), 10);
    fm_pilot_init(&pilot, RATE);
    check_close("feeding no pilot returns a phase anyway",
                fm_pilot_feed(NULL, 0.0f), 0.0, 1e-12);
    check_true("and an uninitialised one is not locked",
               !fm_pilot_locked(NULL));
}


/*
 * The RDS front end, end to end on a synthesised multiplex.
 *
 * What this can and cannot show, stated plainly because the register in
 * .claude/skills/dsp-validation asks for it. It checks the machinery: that
 * the timing search finds the offset the symbols are actually on, that the
 * axis estimator finds the phase the channel left them at, that the
 * differential arithmetic is right, and that all of it survives audio and
 * noise. It cannot check whether "no change means zero" is the right way
 * round, because the encoder below and the decoder under test would both have
 * it backwards and agree. That one is settled by a real capture reading a
 * programme identification that matches its station, in the ticket after this.
 */

#define RDS_BITS 900
static unsigned char data_bits[RDS_BITS];

/* Build a multiplex carrying a known RDS bitstream, and put it on a carrier.
   `axis` rotates the subcarrier away from the pilot's third harmonic, which
   a real channel does and the estimator has to undo. */
static void build_rds(double audio_level, double noise_level, double axis) {
    double phase = 0.0;
    unsigned char encoded[RDS_BITS + 1];

    /* Differential encoding: the channel bit changes when the data bit is 1,
       which is what makes the product of consecutive symbols the data. */
    encoded[0] = 0;
    for (int k = 0; k < RDS_BITS; k++) {
        data_bits[k] = (unsigned char)(noise() > 0.0 ? 1 : 0);
        encoded[k + 1] = (unsigned char)(encoded[k] ^ data_bits[k]);
    }

    for (int n = 0; n < SAMPLES; n++) {
        double t = (double)n / RATE;
        double m = 0.10 * cos(2.0 * M_PI * FM_PILOT_HZ * t);
        double symbol_pos = t * FM_RDS_SYMBOL_RATE_HZ;
        int index = (int)symbol_pos;
        double frac = symbol_pos - index;
        double level, biphase;

        m += audio_level * sin(2.0 * M_PI * 997.0 * t);
        m += audio_level * 0.5 * sin(2.0 * M_PI * 5000.0 * t);
        m += audio_level * 0.3 * cos(2.0 * M_PI * 38000.0 * t + 0.4);

        /* Biphase: half a symbol at the level, half at its negative. */
        level = encoded[(index + 1) % (RDS_BITS + 1)] ? -1.0 : 1.0;
        biphase = frac < 0.5 ? level : -level;
        /* Suppressed carrier: the data multiplies the subcarrier, which is
           exactly three times the pilot, turned by `axis`. */
        m += 0.03 * biphase * cos(2.0 * M_PI * FM_RDS_SUBCARRIER_HZ * t + axis);

        m += noise_level * noise();
        mpx[n] = (float)m;
        phase += 2.0 * M_PI * 75000.0 * m / RATE;
        iq_i[n] = (float)cos(phase);
        iq_q[n] = (float)sin(phase);
    }
}

/* Run a built signal all the way to soft bits. Returns how many, and where
   the decoder thinks the timing and the axis are. */
static size_t run_chain(float *soft, size_t capacity, int *offset,
                        double *axis) {
    static float bb_i[32768], bb_q[32768];
    struct fm_rds_front front;
    size_t n, bb;

    n = fm_discriminate_f(iq_i, iq_q, SAMPLES, out, SAMPLES);
    if (fm_rds_front_init(&front, RATE) < 0)
        return 0;
    bb = fm_rds_front_feed(&front, out, n, bb_i, bb_q, 32768);
    return fm_rds_soft_bits(bb_i, bb_q, bb, soft, capacity, offset, axis);
}

/*
 * How many of the decoded bits match what was sent, once the two streams are
 * aligned. The chain drops whatever arrives before the pilot locks and one
 * symbol to the differential, so the offset into the sent stream is not
 * known in advance and is found by sliding.
 */
static double best_agreement(const float *soft, size_t count) {
    double best = 0.0;

    if (count < 100)
        return 0.0;
    for (int shift = 0; shift + (int)count <= RDS_BITS; shift++) {
        size_t agree = 0;
        for (size_t k = 0; k < count; k++) {
            int decoded = soft[k] < 0.0f ? 1 : 0;
            if (decoded == data_bits[shift + (int)k])
                agree++;
        }
        if ((double)agree / count > best)
            best = (double)agree / count;
    }
    return best;
}

static float soft_bits[4096];

static void test_the_subcarrier_comes_down(void) {
    struct fm_rds_front front;
    size_t n, bb;
    static float bb_i[32768], bb_q[32768];

    build_rds(0.30, 0.0, 0.0);
    n = fm_discriminate_f(iq_i, iq_q, SAMPLES, out, SAMPLES);
    check_int("the front end takes the capture rate",
              fm_rds_front_init(&front, RATE), 0);
    bb = fm_rds_front_feed(&front, out, n, bb_i, bb_q, 32768);

    /* One sample per pilot cycle, from wherever the pilot locked. The signal
       is 0.655 s and the lock gate opens at 0.25, so what is left is about
       0.4 s of 19 kHz. */
    check_true("baseband came out", bb > 5000);
    check_true("at about the pilot rate, not the capture rate",
               bb < (size_t)(0.7 * FM_PILOT_HZ));
    check_true("and nothing came out before the pilot locked",
               bb < (size_t)(0.42 * FM_PILOT_HZ));

    /* A rate that cannot hold the subcarrier is refused rather than decoded
       into nonsense. */
    check_true("a rate too low for the multiplex is refused",
               fm_rds_front_init(&front, 100000.0) < 0);
}

static void test_the_bits_come_back(void) {
    int offset = -1;
    double axis = 99.0;
    size_t count;

    build_rds(0.30, 0.0, 0.0);
    count = run_chain(soft_bits, 4096, &offset, &axis);
    check_true("soft bits came out", count > 300);
    check_true("the timing landed inside a symbol",
               offset >= 0 && offset < FM_RDS_SAMPLES_PER_SYMBOL);
    {
        double agreement = best_agreement(soft_bits, count);
        check_msg(agreement > 0.99,
                  "a clean multiplex decoded %.1f%% of its bits\n",
                  agreement * 100.0);
    }
}

/*
 * The axis, which is the part a suppressed carrier makes necessary.
 *
 * A channel turns the subcarrier by whatever it likes and nothing transmits
 * the angle, so the decoder works it out by squaring. Every angle has to come
 * back -- including the two that would work by accident if the estimator did
 * nothing at all.
 */
static void test_any_axis_works(void) {
    static const double angles[] = { 0.0, 0.4, 1.0, M_PI / 2.0, 2.2, 3.0 };

    for (unsigned a = 0; a < sizeof(angles) / sizeof(angles[0]); a++) {
        int offset;
        double axis;
        size_t count;
        double agreement;

        build_rds(0.30, 0.0, angles[a]);
        count = run_chain(soft_bits, 4096, &offset, &axis);
        agreement = best_agreement(soft_bits, count);
        check_msg(agreement > 0.99,
                  "at axis %.2f rad, %.1f%% of bits decoded\n", angles[a],
                  agreement * 100.0);
    }
}

static void test_it_survives_noise(void) {
    int offset;
    double axis;
    size_t count;
    double agreement;

    build_rds(0.30, 0.05, 0.7);
    count = run_chain(soft_bits, 4096, &offset, &axis);
    agreement = best_agreement(soft_bits, count);
    check_msg(agreement > 0.95, "under noise, %.1f%% of bits decoded\n",
              agreement * 100.0);

    /* And with nothing on the subcarrier at all, the answer must not look
       like a decode: a chain that reports confident bits from an empty band
       is worse than one that reports none. */
    build(FM_PILOT_HZ, 0.10, 0.30, 0.05);
    count = run_chain(soft_bits, 4096, &offset, &axis);
    if (count > 100) {
        double none = best_agreement(soft_bits, count);
        check_msg(none < 0.75,
                  "an empty subcarrier agreed with the data %.1f%% of the "
                  "time\n", none * 100.0);
    }
}

static void test_soft_bits_refuse_nonsense(void) {
    int offset;
    double axis;

    check_size("no baseband, no bits",
               fm_rds_soft_bits(NULL, NULL, 1000, soft_bits, 4096, &offset,
                                &axis), 0);
    check_size("nor too little of it",
               fm_rds_soft_bits(soft_bits, soft_bits, 8, soft_bits, 4096,
                                &offset, &axis), 0);
    check_size("nor no front end at all",
               fm_rds_front_feed(NULL, out, 100, soft_bits, soft_bits, 4096),
               0);
}


/*
 * The real capture, which is the only check here that is worth anything about
 * the *conventions*.
 *
 * Everything above is a round trip: an encoder I wrote feeding a decoder I
 * wrote, and the two would agree just as happily if both had the differential
 * sense backwards. What settles it is the published block code -- a (26,16)
 * shortened cyclic code with five offset words, IEC 62106 -- run over bits
 * that came off the air. The syndrome routine below is deliberately a second
 * implementation living in the check rather than a call into the source: an
 * oracle that shares code with the thing it is checking is not an oracle.
 *
 * If the chain is right, syndromes land far above chance AND they land on one
 * 26-bit alignment, which is a much harder thing to do by accident than
 * simply being above chance.
 *
 * Measured on this capture: 94 hits, 78 of them on residue 11, out of the 91
 * blocks two seconds can hold -- so 86% of blocks decode cleanly, and chance
 * across all 26 residues together would give about 11.
 */

#define RDS_GENERATOR 0x5B9u   /* x^10 + x^8 + x^7 + x^5 + x^4 + x^3 + 1 */

static unsigned rds_syndrome(unsigned long block) {
    unsigned long reg = 0;
    int i;

    for (i = 25; i >= 0; i--) {
        reg = (reg << 1) | ((block >> i) & 1ul);
        if (reg & 0x400ul)
            reg ^= (0x400ul | RDS_GENERATOR);
    }
    return (unsigned)(reg & 0x3FFul);
}

static int rds_is_offset(unsigned syndrome_value) {
    static const unsigned words[] = { 0x0FC, 0x198, 0x168, 0x350, 0x1B4 };
    unsigned i;

    for (i = 0; i < sizeof(words) / sizeof(words[0]); i++)
        if (words[i] == syndrome_value)
            return 1;
    return 0;
}

/* Hits at every 26-bit alignment, for one polarity of the soft bits. */
static long rds_scan(const float *soft, size_t count, int invert,
                     long residues[26]) {
    long total = 0;
    size_t i;
    int r;

    for (r = 0; r < 26; r++)
        residues[r] = 0;
    for (i = 0; i + 26 <= count; i++) {
        unsigned long block = 0;
        int k;
        for (k = 0; k < 26; k++) {
            int bit = (soft[i + (size_t)k] < 0.0f) ^ invert;
            block = (block << 1) | (unsigned long)bit;
        }
        if (rds_is_offset(rds_syndrome(block))) {
            residues[i % 26]++;
            total++;
        }
    }
    return total;
}

static void test_a_real_capture_decodes(void) {
    const char *path = "testfiles/fm_rds_tsf.bin";
    FILE *f = fopen(path, "rb");
    static uint8_t raw[8192000];
    /*
     * Its own multiplex buffer, and it has to hold the whole capture.
     *
     * The synthetic tests share `out`, which is 262144 samples -- 0.65 s at
     * the rate they run and 0.128 s at the capture's 2.048 MS/s, which is
     * less than the quarter second the pilot needs before it may declare a
     * lock. Truncating here produced no bits at all and looked like a broken
     * chain rather than a small buffer.
     */
    static float capture_mpx[4096000];
    static float bb_i[64000], bb_q[64000];
    static float soft[8192];
    struct fm_rds_front front;
    size_t bytes, n, bb, bits;
    long residues[26], total, best = 0, spread = 0;
    int offset, r, at = 0;
    double axis;

    if (!f) {
        check_skip(path);
        return;
    }
    bytes = fread(raw, 1, sizeof(raw), f);
    fclose(f);
    check_true("the capture is the size its sidecar says", bytes == 8192000);

    n = fm_discriminate(raw, bytes / 2, capture_mpx,
                        sizeof(capture_mpx) / sizeof(capture_mpx[0]));
    check_true("the whole two seconds came back", n > 4000000);

    check_int("the front end takes 2.048 MS/s",
              fm_rds_front_init(&front, 2048000.0), 0);
    bb = fm_rds_front_feed(&front, capture_mpx, n, bb_i, bb_q, 64000);

    /* The pilot, against a fact rather than against my own encoder: a
       broadcast pilot is 19 kHz and this receiver's own error is what the
       difference measures. An independent spectrum of the same capture puts
       it at 19000.00 Hz. */
    check_true("the pilot locks on a real station", fm_pilot_locked(&front.pilot));
    check_close("at 19 kHz", fm_pilot_hz(&front.pilot), FM_PILOT_HZ, 1.0);
    check_true("and baseband came out of it", bb > 20000);

    /*
     * The sound, off the same capture. Not a judgement about how it sounds --
     * only a listener can make that -- but the two ways it can be wrong
     * without anyone noticing are checkable: silence, and a level so low it
     * is inaudible. Both look like a working audio path in every log.
     */
    {
        static int16_t pcm[131072];
        struct fm_audio audio;
        size_t made, k, loud = 0;
        double sum = 0.0;

        check_int("the audio path takes the capture",
                  fm_audio_init(&audio, 2048000.0), 0);
        check_int("decimating by 41", audio.decimate, 41);
        made = fm_audio_mono(&audio, capture_mpx, n, pcm, 131072);
        check_true("two seconds of sound came out", made > 90000);
        for (k = made / 2; k < made; k++) {
            sum += (double)pcm[k] * (double)pcm[k];
            if (pcm[k] > 3000 || pcm[k] < -3000)
                loud++;
        }
        check_msg(sqrt(sum / (double)(made - made / 2)) > 2000.0,
                  "the capture's audio is near silence (rms %.0f of 32000)\n",
                  sqrt(sum / (double)(made - made / 2)));
        check_msg(loud > (made - made / 2) / 20,
                  "only %zu of %zu samples reach a tenth of full scale\n",
                  loud, made - made / 2);
    }

    bits = fm_rds_soft_bits(bb_i, bb_q, bb, soft, 8192, &offset, &axis);
    check_true("so did soft bits", bits > 1500);
    /* The axis is whatever the channel left it at and is not predictable;
       what matters is that it is not the zero a broken estimator returns. */
    check_true("on an axis the estimator actually found", fabs(axis) > 0.01);

    total = rds_scan(soft, bits, 0, residues);
    for (r = 0; r < 26; r++) {
        if (residues[r] > best) { best = residues[r]; at = r; }
        spread += residues[r];
    }
    /*
     * 78 measured of the 91 a two-second capture can hold. Sixty leaves room
     * for a worse day without letting a broken chain through, and is still
     * seven times what chance gives across every residue at once.
     */
    check_msg(best >= 60,
              "only %ld blocks passed their syndrome on one alignment "
              "(residue %d of 26, %ld hits in total)\n", best, at, spread);
    check_msg((double)best / (double)spread >= 0.6,
              "the hits did not concentrate on one alignment: %ld of %ld "
              "(%.0f%%)\n", best, spread, 100.0 * best / spread);

    /*
     * And the polarity, which is the convention no round trip can settle.
     * Reading the differential the other way round -- "no change means one" --
     * must give chance and nothing more.
     */
    {
        long wrong = rds_scan(soft, bits, 1, residues);
        long wrong_best = 0;
        for (r = 0; r < 26; r++)
            if (residues[r] > wrong_best) wrong_best = residues[r];
        check_msg(wrong < total / 3,
                  "reading the differential backwards gave %ld hits against "
                  "%ld the right way round; the sense is not being tested\n",
                  wrong, total);
        check_msg(wrong_best < best / 3,
                  "and it found an alignment too: %ld against %ld\n",
                  wrong_best, best);
    }
}


/*
 * The multiplex spectrum, which is the chart that answers "is there RDS on
 * this station at all" before anything tries to decode it.
 *
 * Checked by where the humps land, not by their height: the decimation is a
 * boxcar and the header says so. Three peaks at 19, 38 and 57 kHz, and the
 * gaps between them lower than any of the three.
 */
static void test_the_multiplex_spectrum(void) {
    static float bins[FM_MPX_SPECTRUM_BINS];
    double bin_hz = 0.0;
    size_t n, got;

    build_rds(0.30, 0.0, 0.0);
    n = fm_discriminate_f(iq_i, iq_q, SAMPLES, out, SAMPLES);
    got = fm_multiplex_spectrum(out, n, RATE, bins, FM_MPX_SPECTRUM_BINS,
                                &bin_hz);
    check_true("a spectrum came back", got > 500);
    check_true("with bins fine enough to tell 19 from 38 kHz",
               bin_hz > 0.0 && bin_hz < 1000.0);

    /* Where each subcarrier should be, and the strongest bin near it. */
    {
        struct { const char *name; double hz; } humps[] = {
            { "the pilot", FM_PILOT_HZ },
            { "the stereo subcarrier", 2.0 * FM_PILOT_HZ },
            { "the RDS band", FM_RDS_SUBCARRIER_HZ }
        };
        double heights[3];
        unsigned h;

        for (h = 0; h < 3; h++) {
            int centre = (int)(humps[h].hz / bin_hz + 0.5);
            int k, lo = centre - 40, hi = centre + 40;
            double best = -1e9;

            if (lo < 0) lo = 0;
            if (hi >= (int)got) hi = (int)got - 1;
            for (k = lo; k <= hi; k++)
                if (bins[k] > best)
                    best = bins[k];
            heights[h] = best;
        }

        /* The gaps: halfway between the humps, where a multiplex carries
           nothing. Each must sit below all three. */
        {
            double gaps[2];
            int g;
            for (g = 0; g < 2; g++) {
                double hz = g == 0 ? 28000.0 : 47000.0;
                int centre = (int)(hz / bin_hz + 0.5);
                int k, lo = centre - 20, hi = centre + 20;
                double worst = -1e9;
                if (hi >= (int)got) hi = (int)got - 1;
                for (k = lo; k <= hi; k++)
                    if (bins[k] > worst)
                        worst = bins[k];
                gaps[g] = worst;
            }
            for (h = 0; h < 3; h++) {
                check_msg(heights[h] > gaps[0] + 3.0 &&
                          heights[h] > gaps[1] + 3.0,
                          "%s (%.1f dB) does not stand over the gaps "
                          "(%.1f, %.1f)\n", humps[h].name, heights[h],
                          gaps[0], gaps[1]);
            }
        }
    }

    /* A station with no RDS: the 57 kHz region must not stand out, or the
       chart would say every station carries it. */
    build(FM_PILOT_HZ, 0.10, 0.30, 0.0);
    n = fm_discriminate_f(iq_i, iq_q, SAMPLES, out, SAMPLES);
    got = fm_multiplex_spectrum(out, n, RATE, bins, FM_MPX_SPECTRUM_BINS,
                                &bin_hz);
    {
        int rds = (int)(FM_RDS_SUBCARRIER_HZ / bin_hz + 0.5);
        int gap = (int)(47000.0 / bin_hz + 0.5);
        double at_rds = -1e9, at_gap = -1e9;
        int k;

        for (k = rds - 30; k <= rds + 30 && k < (int)got; k++)
            if (bins[k] > at_rds) at_rds = bins[k];
        for (k = gap - 30; k <= gap + 30 && k < (int)got; k++)
            if (bins[k] > at_gap) at_gap = bins[k];
        check_msg(at_rds < at_gap + 6.0,
                  "a station with no RDS shows %.1f dB at 57 kHz against "
                  "%.1f in the gap\n", at_rds, at_gap);
    }

    check_size("no input, no spectrum",
               fm_multiplex_spectrum(NULL, 1000, RATE, bins, 64, &bin_hz), 0);
    check_size("nor too little of it",
               fm_multiplex_spectrum(out, 100, RATE, bins, 64, &bin_hz), 0);
}


/*
 * The audio path.
 *
 * Checked by what comes out for a known tone in: the right rate, the right
 * number of samples, the audio band passed and the pilot not. A listener is
 * the only judge of whether it sounds like a radio, but "a 1 kHz tone in
 * gives a 1 kHz tone out and 19 kHz does not" is the part that can fail
 * silently -- an audio path with the pilot still in it sounds fine to
 * everybody and is wrong.
 */
static void test_the_audio_rate_needs_no_resampler(void) {
    struct fm_audio audio;

    /* The house rate divides exactly, which is the whole reason the rate is
       chosen rather than fixed at 48 kHz. */
    check_int("the house rate is accepted", fm_audio_init(&audio, 2000000.0),
              0);
    check_int("decimated by a whole number", audio.decimate, 40);
    check_close("giving exactly 50 kHz", fm_audio_rate(&audio), 50000.0, 1e-9);

    check_int("and the FM capture rate", fm_audio_init(&audio, 2048000.0), 0);
    check_int("by 41", audio.decimate, 41);
    check_close("giving 49951 Hz, which a sound card does not mind",
                fm_audio_rate(&audio), 2048000.0 / 41.0, 1e-6);

    check_true("a rate too low to carry a multiplex is refused",
               fm_audio_init(&audio, 100000.0) < 0);
    check_true("and no audio at all", fm_audio_init(NULL, 2000000.0) < 0);
    check_close("which reports no rate", fm_audio_rate(NULL), 0.0, 1e-12);
}

static void test_the_audio_band_gets_through(void) {
    struct fm_audio audio;
    static int16_t pcm[16384];
    size_t n, made;

    /* The count, first: about one sample per `decimate` inputs. */
    build(FM_PILOT_HZ, 0.10, 0.30, 0.0);
    n = fm_discriminate_f(iq_i, iq_q, SAMPLES, out, SAMPLES);
    fm_audio_init(&audio, RATE);
    made = fm_audio_mono(&audio, out, n, pcm, 16384);
    check_true("audio came out", made > 1000);
    {
        size_t expected = n / (size_t)audio.decimate;
        if (expected > 16384)
            expected = 16384;    /* what the buffer had room for */
        check_msg(made == expected,
                  "%zu samples from %zu inputs decimated by %d, room for "
                  "16384\n", made, n, audio.decimate);
    }

    /* Capacity is respected rather than overrun. */
    made = fm_audio_mono(&audio, out, n, pcm, 64);
    check_size("it stops at the room it was given", made, 64);
    check_size("no output buffer, no output",
               fm_audio_mono(&audio, out, n, NULL, 64), 0);
    check_size("nor no input", fm_audio_mono(&audio, NULL, 100, pcm, 64), 0);
}

/*
 * What the filter actually does, which is the part that fails silently.
 *
 * A path that left the 19 kHz pilot in sounds perfectly fine to a listener --
 * nobody hears 19 kHz -- and is wrong in a way that shows up later as a tone
 * beating against something. So the pilot is measured, not assumed.
 */
/*
 * Both tones in one signal, which is the only way to measure the filter here.
 *
 * The level follower normalises whatever it is handed, so running a 1 kHz
 * tone and a 19 kHz tone separately and comparing what comes out measures the
 * follower and not the filter -- it brings both up to the same place. Put
 * them in together and the gain multiplies both equally, so their ratio is
 * the filter's and the follower cancels out.
 */
static double tone_in(const int16_t *pcm, size_t count, double rate,
                      double hz) {
    double re = 0.0, im = 0.0;
    size_t k;

    /* The second half only, so the filters and the follower have settled. */
    for (k = count / 2; k < count; k++) {
        double t = (double)k / rate;
        re += (double)pcm[k] * cos(2.0 * M_PI * hz * t);
        im += (double)pcm[k] * sin(2.0 * M_PI * hz * t);
    }
    return sqrt(re * re + im * im) / (double)(count - count / 2);
}

static void test_the_pilot_does_not_reach_the_speaker(void) {
    struct fm_audio audio;
    static int16_t pcm[65536];
    size_t n, made, k;
    double phase = 0.0;
    double at_1k, at_5k, at_19k, rate;

    /* A 1 kHz tone, a 5 kHz tone and a pilot, all at the same level in the
       multiplex, so what comes out is the filter and nothing else. */
    for (k = 0; k < SAMPLES; k++) {
        double t = (double)k / RATE;
        double m = 0.25 * sin(2.0 * M_PI * 1000.0 * t) +
                   0.25 * sin(2.0 * M_PI * 5000.0 * t) +
                   0.25 * cos(2.0 * M_PI * FM_PILOT_HZ * t);
        phase += 2.0 * M_PI * 75000.0 * m / RATE;
        iq_i[k] = (float)cos(phase);
        iq_q[k] = (float)sin(phase);
    }
    n = fm_discriminate_f(iq_i, iq_q, SAMPLES, out, SAMPLES);
    check_int("the audio path takes this rate", fm_audio_init(&audio, RATE), 0);
    made = fm_audio_mono(&audio, out, n, pcm, 65536);
    check_true("audio came out", made > 4000);
    rate = fm_audio_rate(&audio);

    at_1k = tone_in(pcm, made, rate, 1000.0);
    at_5k = tone_in(pcm, made, rate, 5000.0);
    at_19k = tone_in(pcm, made, rate, FM_PILOT_HZ);

    check_true("1 kHz comes through", at_1k > 100.0);
    /*
     * 5 kHz comes through quieter than 1 kHz, and that is the de-emphasis
     * doing its job rather than the anti-alias filter starting early: 50
     * microseconds is a 3.2 kHz corner, so 5 kHz is meant to be down about
     * 5 dB. A path with no de-emphasis would have them equal and sound
     * harsh.
     */
    check_msg(at_5k < at_1k && at_5k > at_1k / 8.0,
              "5 kHz at %.0f against 1 kHz at %.0f: de-emphasis is not "
              "shaping this\n", at_5k, at_1k);
    /*
     * And the pilot, which is the one that fails silently: nobody hears
     * 19 kHz, so a path that leaves it in sounds perfectly fine and is wrong.
     */
    check_msg(at_19k < at_1k / 10.0,
              "the pilot comes through at %.0f against 1 kHz at %.0f\n",
              at_19k, at_1k);
}


/*
 * Stereo, which is only stereo if the two channels differ.
 *
 * A decoder that quietly played the sum signal into both would pass every
 * check above, sound perfectly fine, and be mono. So this puts a different
 * tone in each channel and measures how much of each reaches the other.
 */
static void test_stereo_separates_the_channels(void) {
    struct fm_audio audio;
    static int16_t frames[131072];
    static float left[65536], right[65536];
    size_t n, made, k;
    double phase = 0.0;
    double rate, l_at_1k, l_at_3k, r_at_1k, r_at_3k;

    /* 1 kHz on the left, 3 kHz on the right, and a pilot so the receiver is
       allowed to believe the difference signal. */
    for (k = 0; k < SAMPLES; k++) {
        double t = (double)k / RATE;
        double l = 0.30 * sin(2.0 * M_PI * 1000.0 * t);
        double r = 0.30 * sin(2.0 * M_PI * 3000.0 * t);
        double m = (l + r) +
                   (l - r) * cos(2.0 * M_PI * 2.0 * FM_PILOT_HZ * t) +
                   0.10 * cos(2.0 * M_PI * FM_PILOT_HZ * t);
        phase += 2.0 * M_PI * 75000.0 * m / RATE;
        iq_i[k] = (float)cos(phase);
        iq_q[k] = (float)sin(phase);
    }
    n = fm_discriminate_f(iq_i, iq_q, SAMPLES, out, SAMPLES);
    check_int("the audio path takes this rate", fm_audio_init(&audio, RATE), 0);
    made = fm_audio_decode(&audio, out, n, NULL, frames, 65536);
    check_true("frames came out", made > 4000);
    check_true("and it says it found a pilot", fm_audio_is_stereo(&audio));
    rate = fm_audio_rate(&audio);

    for (k = 0; k < made; k++) {
        left[k] = (float)frames[k * 2];
        right[k] = (float)frames[k * 2 + 1];
    }
    {
        static int16_t l16[65536], r16[65536];
        for (k = 0; k < made; k++) {
            l16[k] = frames[k * 2];
            r16[k] = frames[k * 2 + 1];
        }
        l_at_1k = tone_in(l16, made, rate, 1000.0);
        l_at_3k = tone_in(l16, made, rate, 3000.0);
        r_at_1k = tone_in(r16, made, rate, 1000.0);
        r_at_3k = tone_in(r16, made, rate, 3000.0);
    }

    check_true("the left channel carries its own tone", l_at_1k > 100.0);
    check_true("and the right carries its own", r_at_3k > 100.0);
    /*
     * Separation, and the number is worth pinning tightly because it moved a
     * long way for a reason worth not undoing.
     *
     * It was 23 to 28 dB, which is poor for a broadcast receiver. The pilot's
     * phase is *doubled* to reach the 38 kHz subcarrier, so whatever noise is
     * on it arrives twice as large on the difference signal -- and the loop
     * was being shoved about by the very subcarrier it was demodulating. The
     * resonator in front of it took separation to 64-66 dB, which is better
     * than most receivers anyone owns.
     *
     * A hundred times is 40 dB: comfortably under what it now achieves and
     * comfortably over what it used to, so a regression that puts the loop
     * back in the multiplex fails here rather than being noticed by ear.
     */
    check_msg(l_at_1k > l_at_3k * 100.0,
              "left separation is %.1f dB: %.0f of its own tone against "
              "%.0f of the right's\n", 20.0 * log10(l_at_1k / l_at_3k),
              l_at_1k, l_at_3k);
    check_msg(r_at_3k > r_at_1k * 100.0,
              "right separation is %.1f dB: %.0f of its own tone against "
              "%.0f of the left's\n", 20.0 * log10(r_at_3k / r_at_1k),
              r_at_3k, r_at_1k);

    /*
     * And the fallback that matters just as much: a station with no pilot has
     * no difference signal, and the noise where it would be must not be added
     * to the sum. Both channels must come out identical.
     */
    build(FM_PILOT_HZ, 0.0, 0.30, 0.05);   /* audio and noise, no pilot */
    n = fm_discriminate_f(iq_i, iq_q, SAMPLES, out, SAMPLES);
    fm_audio_init(&audio, RATE);
    made = fm_audio_decode(&audio, out, n, NULL, frames, 65536);
    check_true("a station with no pilot still plays", made > 4000);
    check_true("and is not called stereo", !fm_audio_is_stereo(&audio));
    {
        size_t differ = 0;
        for (k = made / 2; k < made; k++)
            if (frames[k * 2] != frames[k * 2 + 1])
                differ++;
        check_msg(differ == 0,
                  "%zu frames of a mono station have different channels\n",
                  differ);
    }
    (void)left; (void)right;
}


/*
 * The stereo subcarrier must not drag the loop.
 *
 * This is the check the whole pilot-vs-tuner investigation produced. The
 * correlator multiplies the entire multiplex by the loop's own oscillator, so
 * a station broadcasting in stereo -- a subcarrier at 38 kHz with sidebands
 * reaching down to 23 -- pulled the estimate by tens of ppm, and the pull
 * grew with how loud the station was. Measured on air: a mono station read
 * -12.9 ppm and a stereo one -59.2, same receiver, same correction, minutes
 * apart. A resonator in front of the loop fixed it.
 *
 * The check is that the *same* multiplex, with and without the subcarrier,
 * gives the same answer. Anything else measures the estimator against itself.
 */
static void test_stereo_does_not_drag_the_pilot(void) {
    static const double offsets[] = { -90.0, -30.0, 30.0, 90.0 };
    static const double audio[] = { 0.20, 0.55 };
    unsigned o, a;

    for (o = 0; o < sizeof(offsets) / sizeof(offsets[0]); o++)
    for (a = 0; a < sizeof(audio) / sizeof(audio[0]); a++) {
        double truth = FM_PILOT_HZ * (1.0 + offsets[o] * 1e-6);
        double mono, with_stereo;
        int stereo;

        for (stereo = 0; stereo <= 1; stereo++) {
            struct fm_pilot pilot;
            double phase = 0.0;
            size_t k, n;

            for (k = 0; k < SAMPLES; k++) {
                double t = (double)k / RATE;
                double l = audio[a] * sin(2.0 * M_PI * 997.0 * t);
                double r = audio[a] * sin(2.0 * M_PI * 3100.0 * t);
                double m = 0.10 * cos(2.0 * M_PI * truth * t) + (l + r);

                if (stereo)
                    m += (l - r) * cos(2.0 * M_PI * 2.0 * truth * t);
                phase += 2.0 * M_PI * 75000.0 * m / RATE;
                iq_i[k] = (float)cos(phase);
                iq_q[k] = (float)sin(phase);
            }
            n = fm_discriminate_f(iq_i, iq_q, SAMPLES, out, SAMPLES);
            fm_pilot_init(&pilot, RATE);
            for (k = 0; k < n; k++)
                fm_pilot_feed(&pilot, out[k]);
            check_msg(fm_pilot_locked(&pilot),
                      "%+.0f ppm, audio %.2f, %s: no lock\n", offsets[o],
                      audio[a], stereo ? "stereo" : "mono");
            if (stereo)
                with_stereo = fm_pilot_ppm(&pilot);
            else
                mono = fm_pilot_ppm(&pilot);
        }
        check_msg(fabs(with_stereo - mono) <= 3.0,
                  "%+.0f ppm, audio %.2f: mono reads %+.2f and stereo %+.2f, "
                  "a pull of %+.2f\n", offsets[o], audio[a], mono,
                  with_stereo, with_stereo - mono);
    }
}

int main(void) {
    test_the_discriminator();
    test_the_byte_path_matches();
    test_the_pilot_locks();
    test_the_pilot_measures_the_sample_clock();
    test_it_does_not_lock_to_nothing();
    test_the_phase_tracks();
    test_the_phase_error_is_the_arms_angle();
    test_it_refuses_nonsense();
    test_the_subcarrier_comes_down();
    test_the_bits_come_back();
    test_any_axis_works();
    test_it_survives_noise();
    test_soft_bits_refuse_nonsense();
    test_the_multiplex_spectrum();
    test_the_audio_rate_needs_no_resampler();
    test_the_audio_band_gets_through();
    test_the_pilot_does_not_reach_the_speaker();
    test_stereo_separates_the_channels();
    test_stereo_does_not_drag_the_pilot();
    test_a_real_capture_decodes();

    return check_report("FM multiplex: pilot, subcarrier and soft bits");
}
