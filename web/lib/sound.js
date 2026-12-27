// Plays a sound stream: the station the server is tuned to, in this browser.
//
// Every piece is scheduled on the audio clock behind the one before it, a
// fixed delay after it arrived, so a late arrival eats into the delay and not
// into the sound. No AudioWorklet: a browser offers one only to a secure
// page, and http://<a LAN address> is not one.
//
// `makeContext(rate)` is how the audio clock is opened, given rather than
// called so a check can hand over one that makes no sound.
const SOUND_DELAY_SECONDS = 0.3;
// The receiver's clock and the sound card's disagree by parts per million, and
// a dropped block takes 65 ms at once. Each piece is stretched or squeezed by
// up to this share of itself to bring the delay back, too little to hear.
const SOUND_STRETCH_MAX = 0.005;
// How far behind the delay may grow before the wait is thrown away instead: a
// connection that stalled and then delivered everything at once.
const SOUND_BEHIND_SECONDS = 1.0;

function createSound(makeContext) {
  const make = makeContext || ((rate) => new AudioContext({ sampleRate: rate }));
  let ctx = null;
  let wanted = false;
  let rate = 0, generation = 0;
  let next = 0;              // when the last piece scheduled ends
  let playing = [];          // the pieces scheduled and not finished

  function open(hz) {
    const c = make(hz);
    if (c.resume) c.resume();
    return c;
  }

  function silence() {
    for (const s of playing) s.stop();
    playing = [];
    next = 0;
  }

  function close() {
    silence();
    if (ctx) ctx.close();
    ctx = null;
    rate = 0;
  }

  // `count` frames of one channel as `length`, by straight lines between them.
  function fill(out, pcm, channel, count, length) {
    const step = length > 1 ? (count - 1) / (length - 1) : 0;
    for (let k = 0; k < length; k++) {
      const at = k * step, i = Math.min(Math.floor(at), count - 1);
      const a = pcm[2 * i + channel];
      const b = pcm[2 * Math.min(i + 1, count - 1) + channel];
      out[k] = (a + (b - a) * (at - i)) / 32768;
    }
  }

  return {
    wanted() { return wanted; },
    // How much is scheduled and not heard yet, in seconds.
    waiting() { return ctx ? Math.max(0, next - ctx.currentTime) : 0; },
    // Called from the button press, because a browser opens sound only for one.
    // The rate is a guess until the first piece says.
    play() {
      wanted = true;
      rate = 50000;
      ctx = open(rate);
    },
    stop() { wanted = false; close(); },
    push(msg) {
      const count = msg.pcm.length / 2;
      if (!wanted || !count) return;
      if (msg.rate !== rate) {
        close();
        rate = msg.rate;
        ctx = open(rate);
      }
      // Another tuning: what is scheduled is the station that was left.
      if (msg.generation !== generation) {
        generation = msg.generation;
        silence();
      }
      const now = ctx.currentTime;
      if (next - now > SOUND_DELAY_SECONDS + SOUND_BEHIND_SECONDS) silence();
      if (next <= now) next = now + SOUND_DELAY_SECONDS;

      const off = (SOUND_DELAY_SECONDS - (next - now)) / SOUND_DELAY_SECONDS;
      const length = Math.max(1, Math.round(count * (1 + SOUND_STRETCH_MAX
        * Math.max(-1, Math.min(1, off)))));
      const buffer = ctx.createBuffer(2, length, rate);
      fill(buffer.getChannelData(0), msg.pcm, 0, count, length);
      fill(buffer.getChannelData(1), msg.pcm, 1, count, length);
      const source = ctx.createBufferSource();
      source.buffer = buffer;
      source.connect(ctx.destination);
      source.onended = () => {
        playing = playing.filter((s) => s !== source);
      };
      source.start(next);
      playing.push(source);
      next += length / rate;
    },
  };
}
