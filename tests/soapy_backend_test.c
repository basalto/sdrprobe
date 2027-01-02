/*
 * check-soapy-backend -- what the SoapySDR backend does when the board goes.
 *
 * A B210 that had dropped off the USB bus was told to stop its stream, and
 * the driver's answer to that is to abort the process: 2027-01-02, and no
 * return code to look at. So what is asserted is which calls are *not* made.
 *
 * The library is not linked. These are its functions, for a device that can be
 * pulled out, and a call that would abort the real one is counted.
 */

#include "check.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "runtime/device_backend.h"

#ifdef HAVE_SOAPY

#include <SoapySDR/Device.h>
#include <SoapySDR/Logger.h>

#define BLOCK_BYTES 4096u
#define A_DEVICE ((SoapySDRDevice *)&board)
#define A_STREAM ((SoapySDRStream *)&board.stream)

static struct {
    int stream;
    int reads_left;      /* then it is gone, or the reader asks it to stop */
    int goes;
    int gone;
    int calls_after;     /* of anything at all, once it is gone */
    int deactivated, closed, unmade;
} board;

static struct device_session session;
static int blocks;

static void called(void) { board.calls_after += board.gone; }

void SoapySDR_registerLogHandler(const SoapySDRLogHandler handler) {
    (void)handler;
}
SoapySDRKwargs *SoapySDRDevice_enumerate(const SoapySDRKwargs *args,
                                         size_t *length) {
    (void)args;
    *length = 1;
    return calloc(1, sizeof(SoapySDRKwargs));
}
void SoapySDRKwargsList_clear(SoapySDRKwargs *args, const size_t length) {
    (void)length;
    free(args);
}
const char *SoapySDRKwargs_get(const SoapySDRKwargs *args, const char *key) {
    (void)args; (void)key;
    return NULL;
}
int SoapySDRKwargs_set(SoapySDRKwargs *args, const char *key,
                       const char *val) {
    (void)args; (void)key; (void)val;
    return 0;
}
void SoapySDRKwargs_clear(SoapySDRKwargs *args) { (void)args; }
void SoapySDRStrings_clear(char ***elems, const size_t length) {
    (void)elems; (void)length;
}
SoapySDRDevice *SoapySDRDevice_make(const SoapySDRKwargs *args) {
    (void)args;
    return A_DEVICE;
}
int SoapySDRDevice_unmake(SoapySDRDevice *d) {
    (void)d;
    called();
    board.unmade++;
    return 0;
}
char *SoapySDRDevice_getHardwareKey(const SoapySDRDevice *d) {
    (void)d;
    return NULL;
}
int SoapySDRDevice_lastStatus(void) { return 0; }
bool SoapySDRDevice_hasFrequencyCorrection(const SoapySDRDevice *d,
                                           const int way, const size_t c) {
    (void)d; (void)way; (void)c;
    return false;
}
int SoapySDRDevice_setFrequencyCorrection(SoapySDRDevice *d, const int way,
                                          const size_t c, const double v) {
    (void)d; (void)way; (void)c; (void)v;
    called();
    return 0;
}
char **SoapySDRDevice_listSensors(const SoapySDRDevice *d, size_t *length) {
    (void)d;
    *length = 0;
    return NULL;
}
char **SoapySDRDevice_listTimeSources(const SoapySDRDevice *d,
                                      size_t *length) {
    (void)d;
    *length = 0;
    return NULL;
}
int SoapySDRDevice_setTimeSource(SoapySDRDevice *d, const char *source) {
    (void)d; (void)source;
    return 0;
}
char *SoapySDRDevice_getClockSource(const SoapySDRDevice *d) {
    (void)d;
    called();
    return NULL;
}
char *SoapySDRDevice_readSensor(const SoapySDRDevice *d, const char *key) {
    (void)d; (void)key;
    called();
    return NULL;
}
long long SoapySDRDevice_getHardwareTime(const SoapySDRDevice *d,
                                         const char *what) {
    (void)d; (void)what;
    called();
    return 0;
}
double SoapySDRDevice_getMasterClockRate(const SoapySDRDevice *d) {
    (void)d;
    called();
    return 32e6;
}
double SoapySDRDevice_getSampleRate(const SoapySDRDevice *d, const int way,
                                    const size_t c) {
    (void)d; (void)way; (void)c;
    called();
    return 2e6;
}
int SoapySDRDevice_setSampleRate(SoapySDRDevice *d, const int way,
                                 const size_t c, const double rate) {
    (void)d; (void)way; (void)c; (void)rate;
    called();
    return 0;
}
int SoapySDRDevice_setFrequency(SoapySDRDevice *d, const int way,
                                const size_t c, const double hz,
                                const SoapySDRKwargs *args) {
    (void)d; (void)way; (void)c; (void)hz; (void)args;
    called();
    return 0;
}
double SoapySDRDevice_getFrequency(const SoapySDRDevice *d, const int way,
                                   const size_t c) {
    (void)d; (void)way; (void)c;
    called();
    return 1e8;
}
int SoapySDRDevice_setGainMode(SoapySDRDevice *d, const int way,
                               const size_t c, const bool automatic) {
    (void)d; (void)way; (void)c; (void)automatic;
    called();
    return 0;
}
int SoapySDRDevice_setGain(SoapySDRDevice *d, const int way, const size_t c,
                           const double value) {
    (void)d; (void)way; (void)c; (void)value;
    called();
    return 0;
}
double SoapySDRDevice_getGain(const SoapySDRDevice *d, const int way,
                              const size_t c) {
    (void)d; (void)way; (void)c;
    called();
    return 40.0;
}
SoapySDRStream *SoapySDRDevice_setupStream(
    SoapySDRDevice *d, const int way, const char *format,
    const size_t *channels, const size_t count, const SoapySDRKwargs *args) {
    (void)d; (void)way; (void)format; (void)channels; (void)count; (void)args;
    return A_STREAM;
}
int SoapySDRDevice_closeStream(SoapySDRDevice *d, SoapySDRStream *s) {
    (void)d; (void)s;
    called();
    board.closed++;
    return 0;
}
int SoapySDRDevice_activateStream(SoapySDRDevice *d, SoapySDRStream *s,
                                  const int flags, const long long at,
                                  const size_t count) {
    (void)d; (void)s; (void)flags; (void)at; (void)count;
    called();
    return 0;
}
int SoapySDRDevice_deactivateStream(SoapySDRDevice *d, SoapySDRStream *s,
                                    const int flags, const long long at) {
    (void)d; (void)s; (void)flags; (void)at;
    called();
    board.deactivated++;
    return 0;
}
int SoapySDRDevice_readStream(SoapySDRDevice *d, SoapySDRStream *s,
                              void *const *buffs, const size_t count,
                              int *flags, long long *at, const long wait_us) {
    size_t half = BLOCK_BYTES / 8;

    (void)d; (void)s; (void)flags; (void)at; (void)wait_us;
    if (board.reads_left-- > 0) {
        half = half < count ? half : count;
        memset(buffs[0], 0, half * 4);
        return (int)half;
    }
    if (board.goes) {
        called();
        board.gone = 1;
        return SOAPY_SDR_STREAM_ERROR;
    }
    device_stop(&session);
    return SOAPY_SDR_TIMEOUT;
}

static void count_block(void *ctx, const uint8_t *data, uint32_t bytes) {
    (void)ctx;
    blocks += data && bytes == BLOCK_BYTES;
}

/* Open, stream until it goes or is stopped, and say what the stream said. */
static int run(int reads, int goes) {
    struct device_profile profile;

    memset(&board, 0, sizeof(board));
    memset(&session, 0, sizeof(session));
    board.reads_left = reads;
    board.goes = goes;
    blocks = 0;
    check_int("it opens",
              device_backend_soapy()->open(&session, 0, &profile), 0);
    return device_stream(&session, count_block, NULL, BLOCK_BYTES);
}

static void test_a_stop_is_a_stop(void) {
    check_int("stopped, and not failed", run(4, 0), 0);
    check_int("its blocks came", blocks, 2);
    check_int("the stream is told to stop", board.deactivated, 1);
    device_close(&session);
    check_int("and closed", board.closed, 1);
    check_int("and the device let go", board.unmade, 1);
}

/* Half way through a block too, where there is still something to hand on. */
static void test_a_board_that_goes(void) {
    int reads;

    for (reads = 0; reads < 6; reads++) {
        struct device_clock clock;
        hertz hz = 0;
        uint32_t rate = 0;
        int gain = 0;

        check_true("a stream that failed says so", run(reads, 1) < 0);
        check_int("and nothing is asked of it again", board.calls_after, 0);
        check_true("not a tuning", device_set_frequency_hz(&session, 1000) < 0);
        check_true("nor where it is", device_frequency_hz(&session, &hz) < 0);
        check_true("nor a rate", device_set_sample_rate_hz(&session, 1) < 0);
        check_true("nor its rate", device_sample_rate_hz(&session, &rate) < 0);
        check_true("nor a correction", device_set_ppm(&session, 1.0) < 0);
        check_true("nor a gain", device_set_gain(&session, 1, 1) < 0);
        check_true("nor its gain", device_gain(&session, &gain) < 0);
        check_true("nor its clock", device_clock_status(&session, &clock) < 0);
        check_true("nor to stream", device_stream(&session, count_block, NULL,
                                                  BLOCK_BYTES) < 0);
        device_close(&session);
        check_int("nor to close", board.calls_after, 0);
        check_true("and the session is closed", session.handle == NULL);
    }
}

int main(void) {
    test_a_stop_is_a_stop();
    test_a_board_that_goes();
    return check_report("the B210's backend, and a board that is pulled out");
}

#else

int main(void) {
    check_true("without SoapySDR there is no such backend",
               device_backend_soapy() == NULL);
    return check_report("the B210's backend (built without SoapySDR)");
}

#endif
