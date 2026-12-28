#ifndef SIGNAL_PROBE_H
#define SIGNAL_PROBE_H

#include <stddef.h>

/*
 * What a signal is, for a signal nobody has identified.
 *
 * The survey says something is transmitting; the decode views say what a
 * *known* technology is saying. Between the two there is a gap, and this is
 * it: measurements that need nothing transcribed from any standard, so they
 * work before anybody knows what they are looking at.
 *
 * That is the rule for what belongs here and it is worth stating, because
 * without it this becomes a junk drawer: **a measurement belongs in
 * signal_probe when it needs no sequence.** Oerder-Meyr symbol timing needs
 * none; a cyclic-prefix autocorrelation needs none; a Zadoff-Chu correlation
 * needs the sequence and stays in lte_dsp.
 *
 * No receiver, no samples beyond the ones handed in (ADR-0012).
 */

/*
 * Where a carrier is, and how much of the channel is standing still in it.
 *
 * Neither field name is a term of art, because neither measurement is a
 * standard one, and borrowing a standard name for a near neighbour is how a
 * reader ends up trusting the wrong thing:
 *
 *   `carrier_over_noise_db` is *not* carrier-to-noise ratio. C/N is a carrier
 *   against noise integrated over a stated bandwidth; this is the carrier's
 *   line against the median of SIGNAL_FLOOR_PROBES single-frequency probes
 *   spread across the capture. It answers "is there a line here at all",
 *   and it is not comparable to a C/N quoted anywhere else.
 *
 *   `carrier_power_fraction` is the fraction of the channel's power sitting
 *   in the unmodulated part of the carrier, 0 to 1 -- the closest standard
 *   idea is the residual-carrier ratio of an AM signal, and this is measured
 *   over whatever channel width the caller passes rather than over a
 *   modulation the receiver knows. It separates two signals with identical
 *   power and identical prominence: a bare tone puts nearly all of its power
 *   in one constant, and anything carrying information spreads it across the
 *   bandwidth it occupies.
 *
 * On air: a recording of 75.000 MHz reads a carrier 57 dB over its floor with
 * no sideband at any ILS marker tone -- a clock harmonic reaching the antenna,
 * with nothing on it to decode -- where the survey could only say that
 * something was there and that the band plan calls the frequency
 * aeronautical.
 */
struct signal_carrier {
    int found;
    double offset_hz;     /* from the centre the samples were taken at */
    double magnitude;     /* of the line itself */
    double carrier_over_noise_db;  /* the line, over the median probe */
    double carrier_power_fraction; /* 0 to 1, how much of it stands still */
};

/*
 * The strongest line between `low_hz` and `high_hz`, **skipping `guard_hz`
 * either side of zero**.
 *
 * The guard is not optional politeness. The receiver's own DC offset sits at
 * exactly +0 Hz and is the strongest thing in any capture, at an empty
 * frequency as readily as an occupied one -- a search over a window that
 * contains zero finds it every time and then measures its sidebands. Three
 * runs of this analysis were thrown away to that before the guard existed,
 * and the tell was a control at an empty frequency reporting a *stronger*
 * carrier than the signal under test.
 *
 * So: tune off the signal, or pass a guard. A caller that genuinely wants to
 * look at zero passes 0 and means it.
 *
 * `channel_hz` is the width the energy is compared against -- the occupied
 * bandwidth the survey measured, or a few times the widest thing expected.
 *
 * Returns 1 when a carrier was found.
 */
int signal_find_carrier(const float *i_samples, const float *q_samples,
                        size_t pair_count, double sample_rate,
                        double low_hz, double high_hz, double guard_hz,
                        double channel_hz, struct signal_carrier *out);

/*
 * Above this fraction of the channel standing in one constant, there is
 * nothing riding the carrier worth looking for.
 *
 * **Re-measured after the statistic became a mean over segments**, because
 * every number behind the old 0.80 came from the unsegmented form and a
 * segmented mean cannot reproduce them -- if it could, it would not have
 * fixed anything. The corpus, over the whole of each capture:
 *
 * | signal | unsegmented | segmented |
 * | --- | --- | --- |
 * | a synthetic tone, no drift | 1.000 | 1.000 |
 * | the 75.0005 MHz harmonic, 2 s | **0.779** | **0.923** |
 * | Mode S, `adsb_cpr_pair` | 0.253 | 0.327 |
 * | FM broadcast, `fm_rds_tsf` | 0.000 | 0.145 |
 * | TETRA, `tetra_cc17` | 0.001 | 0.100 |
 * | GSM, `gsm_arfcn_69` | 0.000 | 0.063 |
 * | LTE, `lte_b20_pci28` | 0.000 | 0.028 |
 *
 * The negatives all rose, because within one segment a modulated signal is
 * partly coherent -- and the one positive rose further and in the direction
 * that matters: 0.779 was *below* this threshold and called a bare carrier
 * modulated, which is the defect
 * (`.scratch/standing-fraction-drifts/`).
 *
 * **0.80 stands**, and the margins are what say so: it sits 0.12 under the
 * lowest positive and 0.47 above the highest negative. Lopsided on purpose --
 * the positives are what drift and the fix bought them 0.14 of headroom,
 * while nothing in the corpus reads between 0.33 and 0.92, so there is no
 * measurement to justify moving it into that gap.
 *
 * On the one sample block both shipped callers hand it, **every verdict in
 * that table is unchanged** by the segmenting; only the numbers move.
 */
/* Probes across the search window, medianed. Enough that a handful landing
   on other signals cannot move the answer. */
#define SIGNAL_FLOOR_PROBES 33

/*
 * How many blocks of the decimated channel one segment of the standing
 * fraction holds.
 *
 * **The statistic is a mean over segments and not over the look**, and that
 * is not tidiness: mixed at one fixed frequency, a carrier drifting even a
 * fraction of a hertz walks out of phase across a long observation and the
 * global mean cancels against itself -- which reads exactly like modulation,
 * because modulation is what the statistic is looking for. Measured on the
 * 75.0005 MHz recording, the unsegmented form fell from 0.921 at 0.2 s to
 * **0.779 at 2 s** and turned a bare carrier into a modulated one
 * (`.scratch/standing-fraction-drifts/`). A synthetic carrier makes it
 * unmistakable: at 5 Hz/s it went 1.000 at 0.07 s to 0.022 at 2 s, and with
 * the drift removed it read 1.000 at every length.
 *
 * The length is a trade with a floor and a ceiling, and both were measured.
 * Short segments are biased upward -- one block reads exactly 1.0, so B
 * blocks of noise read about 1/B -- and long ones cancel. A bare carrier over
 * 2 s in the narrowest channel the callers can ask for, against drift:
 *
 * | drift | B=64 | B=128 | B=256 |
 * | --- | --- | --- | --- |
 * | 0 Hz/s | 1.000 | 1.000 | 1.000 |
 * | 5 | 0.996 | 0.982 | 0.932 |
 * | 10 | 0.982 | 0.932 | 0.766 |
 * | 20 | 0.932 | 0.765 | 0.442 |
 * | 50 | 0.671 | 0.357 | 0.188 |
 *
 * against a noise floor of 0.015 at B=64, 0.007 at 128, and a modulated
 * carrier at 0.033 and 0.018. **64 has the most drift margin of the three and
 * still keeps noise an order of magnitude under the threshold**, so it is 64:
 * it holds a bare carrier over 0.98 out to 10 Hz/s, which at 75 MHz is
 * 0.13 ppm per second. Both shipped callers floor the channel at
 * SURVEY_CARRIER_MIN_CHANNEL_HZ, four times wider than that table's channel,
 * so a segment there is 3.2 ms rather than 12.8 and the margin is larger
 * again.
 *
 * The per-segment fractions are **averaged**, rather than their numerators
 * and denominators being summed. The two are indistinguishable on anything
 * power-stationary -- identical to three decimals across every case above,
 * since the segments then share a denominator -- and they part company on a
 * carrier that keys on and off, where averaging the fractions returns the
 * duty (0.11 at a tenth, 0.51 at a half) and summing returns nearly 1
 * (0.790 and 0.958). The duty is what the unsegmented form gave, so
 * averaging is the change that leaves every other answer alone.
 */
#define SIGNAL_STANDING_SEGMENT_BLOCKS 64

#define SIGNAL_BARE_FRACTION 0.80

/*
 * And a line has to *be* there before its shape means anything. This is the
 * mistake the tool made on its first run over real captures: an empty
 * frequency has no constant in it either, so `carrier_power_fraction` reads 0.00 there
 * exactly as it does for a busy channel, and calling that "modulated" is
 * reporting a signal where there is none.
 *
 * The threshold is measured, not chosen. A search over thousands of
 * frequencies takes the largest of thousands of noise samples, so pure noise
 * reliably produces a "line": ten draws gave 8.2 to 13.6 dB over the median
 * floor. Fifteen sits above that, against 49.8 dB for the bare carrier at
 * 75.000 MHz. Below it the honest answer is that nothing was found -- which
 * is also the right answer for a *pulsed* transmission like Mode S, whose
 * energy is real and whose standing carrier is not: adsb_cpr_pair.bin reads
 * -2.0 dB and is correctly reported as no carrier rather than as a bare one.
 */
/*
 * How much of the capture the coarse scan looks at, and why the grid is tied
 * to it.
 *
 * `signal_find_carrier()` scans coarsely and then refines. **The grid step has
 * to be no wider than the line it is hunting**, and this is the part that was
 * wrong: it was `rate/probe * 4`, four times the main lobe of a mix over
 * `probe` pairs, so a line could sit one or three lobe-widths from both
 * bracketing probes -- on the sinc nulls -- and read as nothing at either.
 *
 * That is not a corner case, it is a comb of blind frequencies every
 * `rate/probe*4` hertz. Measured on the shipped code: a **noise-free** tone at
 * 120 000 Hz is found exactly, and the same tone at 120 010 or 120 030 Hz is
 * lost completely, the search returning a frequency 36-58 kHz away. Every
 * fixture and every capture had simply landed elsewhere -- the synthetic tests
 * use 120 000 Hz, which falls exactly on the grid.
 *
 * So the grid is `rate/coarse` now: every frequency is within half a lobe of a
 * probe, which costs at worst 3.9 dB of scalloping and never a null.
 *
 * The length is measured where it breaks, not chosen. A shorter coarse probe
 * is cheaper and buys that with processing gain, so the question is the shortest probe on which
 * nothing in the corpus is lost. Over 24 draws of a tone placed anywhere in a
 * 400 Hz span, under noise 30 times its own amplitude: 8192 loses 2, 16384
 * loses 1, **32768 and 65536 lose none**. 32768 is not safe, though, for a
 * reason the noise test cannot see -- a swept carrier has no line to find, and
 * the one the search settles on reads 16.3 dB against a 15 dB bar, so a
 * 16.4 ms coarse look lands somewhere marginally worse and reads 11.4 dB,
 * turning "a modulated carrier" into "no carrier". 65536 reproduces the
 * shipped answer on that fixture to 0.1 dB.
 *
 * What it is worth: `check-signal-probe` goes from 105 s to 30 s, the real
 * capture's numbers are unchanged to the digit, and the same saving is taken
 * on air by every candidate the survey's confirmation pass measures.
 */
#define SIGNAL_COARSE_PAIRS 65536    /* a power of two: see below */

/*
 * That grid is exactly a transform's bins, so one transform answers all of it.
 *
 * Asked one frequency at a time, the survey's 80 kHz window was 2 600 passes
 * over 65536 pairs: **610 ms for a 65.5 ms block**, inside the loop that
 * serves the browser, so measuring a candidate heard five blocks of thirty.
 * With the transform a block is about 25 ms, nearly all of it refinement, and
 * 152 searches over testfiles/ came back identical.
 *
 * `re` and `im` hold `size` each, a power of two no larger than
 * SIGNAL_COARSE_PAIRS, and come back as the sum of the first `count` samples
 * mixed down by `low_hz + k * sample_rate / size`.
 */
void signal_coarse_lines(const float *i_samples, const float *q_samples,
                         size_t count, size_t size, double low_hz,
                         double sample_rate, double *re, double *im);

#define SIGNAL_CARRIER_PRESENT_DB 15.0

enum signal_verdict {
    SIGNAL_NOTHING = 0,   /* no line stands above the floor beside it */
    SIGNAL_BARE,          /* a line, and the channel is almost all of it */
    SIGNAL_MODULATED      /* a line, and there is much else beside it */
};

static inline enum signal_verdict
signal_carrier_verdict(const struct signal_carrier *c) {
    if (!c || !c->found || c->carrier_over_noise_db < SIGNAL_CARRIER_PRESENT_DB)
        return SIGNAL_NOTHING;
    return c->carrier_power_fraction >= SIGNAL_BARE_FRACTION ? SIGNAL_BARE : SIGNAL_MODULATED;
}

static inline const char *signal_verdict_name(enum signal_verdict v) {
    switch (v) {
    case SIGNAL_BARE:      return "a bare carrier";
    case SIGNAL_MODULATED: return "a modulated carrier";
    default:               return "no carrier";
    }
}

static inline int signal_is_bare_tone(const struct signal_carrier *c) {
    return signal_carrier_verdict(c) == SIGNAL_BARE;
}

/* ------------------------------------------------------------------ *
 * Does it have a symbol rate?
 * ------------------------------------------------------------------ */

/*
 * Oerder and Meyr, out of `tetra_dsp` where it was welded to 18 kBd.
 *
 * A linearly modulated signal with excess bandwidth puts a line at its symbol
 * rate in the squared magnitude, and the *phase* of that line is where the
 * symbols are. `tetra_dsp.c`'s own comment says this "is the same statistic
 * that says a carrier is TETRA at all", which is exactly why it belongs a
 * layer down: for a signal nobody has identified, the question is not "is the
 * line at 18 kBd strong" but "is there a line, and where".
 *
 * `signal_symbol_line()` is the measurement at one rate -- the generalisation,
 * with the two rates passed rather than compiled in. It returns the timing as
 * a fraction of a symbol period and, through `strength`, the size of the line
 * against the mean power: near zero for noise and for a constant-envelope
 * modulation, well above it for a filtered one.
 */
double signal_symbol_line(const float *i_samples, const float *q_samples,
                          size_t pair_count, double sample_rate,
                          double symbol_rate_bd, double *strength);

/*
 * There is deliberately no blind search for the rate here, and the reason is
 * measured rather than assumed.
 *
 * A scan of this line over 1-250 kBd, scored against a *local* floor so the
 * envelope's own low-frequency skirt cannot win, finds both TETRA captures at
 * 17998 Bd -- 0.01% off, at 37.8 and 37.5 times the floor beside them. It
 * also finds a line at 3466.9 Bd, at 28.6, in a 25 kHz slice of a GSM
 * capture. That is not an error: 3466.9 is twice GSM's 1733 Hz burst rate,
 * and it is a real periodicity in the envelope.
 *
 * Which is the finding. Oerder-Meyr detects periodicity in the squared
 * magnitude, and a burst grid is periodicity in the squared magnitude. At a
 * *known* rate the statistic answers "are the symbols here", which is what
 * tetra_dsp asks it and why that works; searched blind it cannot tell a symbol
 * rate from a frame rate, and 28.6 against 37.5 is not a separation anything
 * can be built on. `.scratch/signal-probe/issues/02-*.md` has the table.
 */

/* ------------------------------------------------------------------ *
 * Does it repeat?
 * ------------------------------------------------------------------ */

/*
 * A burst grid found from decided symbols alone, out of `tetra_dsp` where the
 * profile was sized to one TETRA timeslot.
 *
 * Its own comment there already said it "works before anybody knows which
 * technology this is", and needing nothing transcribed from a standard is the
 * rule for what belongs in this file. `profile[k]` is how often the symbol at
 * position k of the period equals the one a period earlier: a burst is a
 * *mixture* -- a training sequence near 1, data near the chance rate -- and
 * it is the mixture rather than any one value that says a grid is there.
 *
 * The caller must hand in symbols demodulated **contiguously**. This counts
 * matches at a fixed lag, so a stream stitched from chunks that each began at
 * their own timing phase has a discontinuity at every join and the profile
 * smears every position together.
 */
#define SIGNAL_PROFILE_MAX 512

struct signal_repeat {
    int period;         /* symbols, 0 when none stands out */
    float repeat;       /* matches at that period */
    float runner_up;    /* the best period that is not a multiple of it */
    int fixed;          /* profile positions above 0.9 */
    int varying;        /* profile positions below 0.4 */
    int profile_len;    /* 0 when the period is longer than the profile */
    float profile[SIGNAL_PROFILE_MAX];
};

int signal_repeat_find(const unsigned char *symbols, int count,
                       int low, int high, struct signal_repeat *out);

/* ------------------------------------------------------------------ *
 * Does it repeat at a period, in the samples themselves?
 * ------------------------------------------------------------------ */

/*
 * Both out of `scripts/signal_periodicity.c`, which was a `main()`, so nothing
 * in the program could call either.
 *
 * Neither has a sequence model in it, and both are immune to the receiver's
 * tuning error: a frequency offset contributes the same constant phase to
 * every term of a lag correlation, and the magnitude discards it. That is what
 * makes them usable on a signal nothing here can demodulate -- folding at a
 * period is how band 28 was found to be carrying 5G NR rather than a weak LTE
 * cell.
 */
double signal_lag_correlation(const float *i_samples, const float *q_samples,
                              size_t at, size_t lag, size_t window);

/*
 * Correlate against a copy `lag` later, fold the result over the lag, and see
 * whether one phase stands out. A burst that really sits at a fixed phase of
 * the period averages up while everything else averages down.
 *
 * `step` is how finely the period is divided, and it is raised when necessary
 * so the fold fits SIGNAL_FOLD_SLOTS: a fixed ceiling keeps this
 * allocation-free, and raising the step *lowers* the work, since the number of
 * correlations is `pair_count / step`.
 */
#define SIGNAL_FOLD_SLOTS 512

struct signal_fold {
    double peak;    /* the best slot's mean correlation */
    double floor;   /* the median slot -- what the peak must stand above */
    double ratio;   /* peak over floor: the number to read */
    size_t phase;   /* samples into the period where the peak sits */
    int slots;      /* how many the period was divided into */
    size_t step;    /* what the step was raised to, if it was */
};

int signal_fold_at(const float *i_samples, const float *q_samples,
                   size_t pair_count, size_t lag, size_t window, size_t step,
                   struct signal_fold *out);

/* ------------------------------------------------------------------ *
 * How long is a burst, and how much of the time is it there?
 * ------------------------------------------------------------------ */

/*
 * The one feature of the usual monitoring chain this program had in no form
 * at all.
 *
 * `survey_measure_duty()` folds one *block* at a time, and a block is 65.5 ms,
 * so a 120 microsecond Mode S squitter and a continuous broadcast carrier are
 * the same measurement to it -- a factor of five hundred, and the difference
 * between a transmitter and a transmission. This measures the envelope
 * instead, at sample resolution.
 *
 * **What counts as one burst is the caller's decision, and it has to be**:
 * Mode S sends 0.5 microsecond pulses inside a 120 microsecond frame, so at
 * pure sample resolution the answer is "hundreds of one-sample bursts" and
 * that is true and useless. `min_gap_seconds` is the silence that separates
 * two bursts rather than dividing one; runs closer together than that are the
 * same burst. Pass it wider than the modulation's own gaps and narrower than
 * the spacing between transmissions.
 */

/*
 * The threshold is the geometric middle of the envelope, in decibels: halfway
 * between a low percentile (what the quiet parts read) and a high one (what
 * the loud parts read). Not an absolute level, because the R820T's gain moves
 * and nothing here knows the antenna -- the same reason RSRP is dBFS rather
 * than dBm, and it means a burst measurement does not carry between buffers
 * at different gains.
 */
#define SIGNAL_BURST_FLOOR_PCT 0.10
#define SIGNAL_BURST_OVER_FLOOR_DB 6.0

/* How many pairs are looked at. One block is 131072, and a longer capture is
   truncated rather than allocated for: this stays allocation-free like the
   rest of the file, and a burst pattern is a property of the signal that a
   longer look does not change. */
#define SIGNAL_BURST_SAMPLES 262144

/*
 * Below this much contrast between those two there is no burst structure to
 * find: the buffer is continuously occupied, or continuously empty, and a run
 * finder over it returns runs of noise crossing its own threshold. Measured
 * rather than chosen -- see the table in
 * `.scratch/signal-probe/issues/04-*.md`.
 */
#define SIGNAL_BURST_CONTRAST_DB 12.0

/*
 * And above this much occupancy there is no burst structure worth reporting
 * either, however much the envelope varies: a buffer busy more of the time
 * than not is being described by its modulation rather than by its
 * transmissions.
 *
 * This is the measurement that separates the two cases contrast cannot. At
 * the default gap an LTE downlink reads 191 "bursts" of 354 us -- which are
 * its own OFDM symbols -- and 80% occupancy, while Mode S reads 4 bursts of
 * 114 us and 0.4%. The contrasts are 20.5 dB and 26.1: close enough that no
 * threshold on contrast tells them apart, and a factor of two hundred apart
 * in occupancy.
 *
 * A genuinely bursty transmitter with a duty above this is reported as busy
 * rather than as bursts, which is the conservative failure: "occupied most of
 * the look" is true of it, where a burst list would not be. `adsb_modes1.bin`
 * is that case -- dense enough that its frames merge -- and it is why the
 * capture with known provenance is the one the checks rest on.
 */
#define SIGNAL_BURST_MAX_OCCUPANCY 0.30

/*
 * The silence that separates two transmissions rather than dividing one,
 * measured. Swept over five values across every capture here:
 *
 *   at 5 us   an unmodulated carrier reads 345 bursts -- noise crossing
 *   at 20 us  it still reads 33
 *   at 100 us it reads none, and Mode S reads 4 bursts of 114 us, which is
 *             a 112-bit frame's 120 us
 *   at 500 us Mode S's own frames merge into one and the length is wrong
 *
 * So 100 us is the widest gap that still resolves the shortest transmission
 * this receiver is likely to meet, and the narrowest that does not find
 * structure in noise. A caller who knows better should pass better.
 */
#define SIGNAL_BURST_GAP_DEFAULT 0.0001

/* Hysteresis either side of the threshold, so an envelope hovering on it does
   not chatter a single burst into dozens. */
#define SIGNAL_BURST_HYSTERESIS_DB 2.0

/* How many burst lengths are kept for the median. The count is exact however
   many there are; past this the median is over the first of them, and
   `sampled` says so rather than leaving a reader to assume otherwise. */
#define SIGNAL_BURST_KEPT 4096

/*
 * Why there was nothing to report, when there was nothing. Kept apart because
 * they are different findings and a reader who takes one for the other looks
 * in the wrong place: LEVEL is a carrier or an empty channel, and BUSY is a
 * transmitter that has not stopped.
 */
enum signal_burst_verdict {
    SIGNAL_BURST_LEVEL = 0,  /* the envelope does not vary at this smoothing */
    SIGNAL_BURST_BUSY,       /* it does, and it is busy more often than not */
    SIGNAL_BURST_SEPARABLE   /* bursts, with idle between them */
};

struct signal_bursts {
    int found;            /* 1 only for SIGNAL_BURST_SEPARABLE */
    enum signal_burst_verdict verdict;
    int count;            /* bursts wholly inside the buffer */
    int truncated;        /* runs touching an edge, excluded from the stats */
    int sampled;          /* how many of `count` the medians are over */
    double contrast_db;   /* the high percentile over the low one */
    double occupancy;     /* fraction of the buffer inside a burst, 0 to 1 */
    double median_seconds;
    double shortest_seconds;
    double longest_seconds;
    double median_gap_seconds;
};

/*
 * Returns 1 when a burst structure was measured.
 *
 * A run touching either end of the buffer is **excluded rather than
 * measured**: it was cut by the buffer and not by the transmitter, so its
 * length is an artefact. Averaging half a burst into the median biases every
 * answer the same direction, which is the worst kind of quiet error, so those
 * runs are counted separately in `truncated` and left out of the statistics.
 * They still count towards `occupancy`, which is about how much of the buffer
 * was busy and does not care where a burst began.
 */
int signal_find_bursts(const float *i_samples, const float *q_samples,
                       size_t pair_count, double sample_rate,
                       double min_gap_seconds, struct signal_bursts *out);

/* ------------------------------------------------------------------ *
 * Where in the buffer to look
 * ------------------------------------------------------------------ */

/*
 * Every other measurement here reads a prefix of the buffer it is handed:
 * `SIGNAL_COARSE_PAIRS` is 32.8 ms at 2 MS/s and `SIGNAL_BURST_SAMPLES` is
 * 131 ms. That is right for a signal that is always on and for one whose
 * frames arrive every few milliseconds, which is everything this program
 * decodes -- and wrong for a transmitter that speaks once when somebody
 * presses a button.
 *
 * The cost of getting it wrong is not a weak answer, it is a **confident
 * wrong one**: given 32.8 ms of noise the coarse search returns the bottom
 * edge of its own search window and the refinement polishes that to a decimal
 * place. A 434 MHz capture holding four transmissions at up to 57 dB over the
 * floor was reported empty at every frequency asked about, and re-recorded
 * for nothing.
 *
 * This finds the window to hand them. It is deliberately *not* built into
 * `signal_find_carrier()`: a caller measuring a continuous carrier should not
 * pay for a scan of the whole buffer, and a caller comparing a signal against
 * a control needs to be able to say which window each answer came from.
 *
 * It watches a band rather than a channel, because the whole point is to find
 * a transmission whose frequency is not yet known -- pass the width of the
 * search window the carrier will be looked for in, not the channel it will
 * finally be measured over.
 */
struct signal_activity {
    int found;              /* 1 when a window stands out of the rest */
    int uniform;            /* level throughout: any window is as good */
    size_t offset_pairs;    /* where the busiest run starts */
    size_t pair_count;      /* how long it is */
    double over_floor_db;   /* the busiest chunk over the quietest quarter */
    double duty;            /* fraction of the buffer that was busy, 0 to 1 */
    int run_count;          /* separate busy runs seen in the whole buffer */
};

/*
 * Returns 1 when `offset_pairs`/`pair_count` are worth using, which includes
 * the uniform case -- there the window is the whole buffer and `uniform` says
 * the choice did not matter.
 *
 * Returns 0 only when it could not look at all (no buffer, a band wider than
 * the sample rate, fewer chunks than a comparison needs). **A quiet buffer is
 * not a refusal**: it reports the loudest window it found and an
 * `over_floor_db` near zero, because "I looked everywhere and it is all the
 * same" is an answer, and the caller's own carrier verdict is what decides
 * whether anything is there.
 */
int signal_find_activity(const float *i_samples, const float *q_samples,
                         size_t pair_count, double sample_rate,
                         double centre_hz, double band_hz,
                         struct signal_activity *out);

/* ------------------------------------------------------------------ *
 * Does the envelope carry anything, and does the frequency sit on levels?
 * ------------------------------------------------------------------ */

/*
 * Two statistics of the channel, once it has been mixed to zero and filtered
 * to its own width. **Both need that isolation**, which is the trap ticket 02
 * fell into: measured across a 2 MHz capture, the envelope of any narrow
 * signal is the envelope of the noise beside it, and so is its instantaneous
 * frequency.
 *
 * `variation` is the coefficient of variation of the magnitude -- the
 * standard deviation over the mean. It splits everything that holds a
 * constant envelope from everything that does not, without naming either.
 * `peak_over_mean_db` is the same question asked at the top of the
 * distribution.
 *
 * `frequency_spread_hz` is the scatter of the instantaneous frequency, which
 * is a width the spectrum cannot give: occupied bandwidth counts where the
 * power is, and this counts where the *carrier* goes.
 *
 * A count of frequency levels -- bin the instantaneous frequency, count the
 * modes, call the spacing an FSK deviation -- **is not here and was not
 * built**. The spread measured first says why it would not work: an empty
 * channel's instantaneous frequency spreads 8.7 kHz in a 25 kHz channel and
 * TETRA's spreads 5.0 kHz in the same one, so the noise is *wider* than the
 * signal and any histogram of a real capture is mostly noise's. It needs a
 * signal-to-noise this receiver and antenna do not give on a narrow channel.
 *
 * **What this measures is the envelope over the whole look, which is not the
 * same as the envelope of the modulation.** GSM is GMSK -- constant envelope
 * by construction -- and reads 0.29 to 0.79 here, because it is also TDMA and
 * the envelope goes to nothing between timeslots. Read this beside
 * signal_find_bursts(): a low variation means constant envelope only for
 * something that does not stop.
 */
struct signal_envelope {
    int found;
    double variation;           /* sd(|z|) / mean(|z|), 0 for a bare tone */
    double peak_over_mean_db;
    double frequency_spread_hz;
    double mean_frequency_hz;   /* residual offset of the isolated channel */
};

/*
 * Below this level there is nothing to measure: eight bits is about 45 dB, so
 * a variation computed on a signal far down the range is measuring the
 * quantiser rather than the modulation.
 */
#define SIGNAL_ENVELOPE_MIN_RMS 0.002

/*
 * Complex Gaussian noise has a Rayleigh magnitude, whose coefficient of
 * variation is sqrt(4/pi - 1) = 0.523 exactly. That is the number to compare
 * against, because it is what an empty channel reads and also what OFDM reads
 * -- a sum of many independent subcarriers is Gaussian by the central limit
 * theorem, which is the same reason its peak-to-average is punishing.
 */
#define SIGNAL_ENVELOPE_RAYLEIGH 0.5227

/*
 * Measured across every capture here, in a channel isolated to its own width:
 *
 *   FM broadcast, continuous          0.032
 *   a bare carrier, 5 kHz channel     0.137
 *   a bare carrier, 20 kHz channel    0.248
 *   TETRA, pi/4-DQPSK                 0.252 and 0.272
 *   GSM at one carrier                0.291
 *   an empty channel                  0.545 and 0.554   <- Rayleigh
 *   GSM at another                    0.792
 *   Mode S, pulsed                    1.057
 *   an LTE downlink, OFDM             1.098
 *
 * So 0.30 sits under every signal whose envelope is contained and a factor of
 * 1.8 under what an empty channel reads, and 0.90 sits over everything but
 * the two that vary more than noise does.
 *
 * The band between them is where an empty channel sits, so nothing is said
 * about it. And what is said either side is said weakly: a bare carrier in
 * noise reads 0.248 and filtered pi/4-DQPSK reads 0.252, the same number, so
 * "contained" is true of both and separates neither. This statistic is a
 * scale rather than a classifier, and `carrier_power_fraction` is what tells
 * those two apart.
 */
#define SIGNAL_ENVELOPE_CONTAINED 0.30
#define SIGNAL_ENVELOPE_RESTLESS 0.90

int signal_envelope_stats(const float *i_samples, const float *q_samples,
                          size_t pair_count, double sample_rate,
                          double carrier_hz, double channel_hz,
                          double full_scale,
                          struct signal_envelope *out);

#endif
