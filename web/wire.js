// The wire format's one reader (viewer_message.c and viewer_link.c write it): binary
// headers and JSON payloads decoded in one place, so a message type is a
// named constant here instead of a literal repeated in every view that
// dispatches on it. Before this file existed the comment in
// `src/viewer_page.h` admitted the duplication outright: "the browser's
// copy of the wire format lives here beside the page". One reader today,
// and still one after ticket 07's remaining views each need it.
const MSG_SPECTRUM = 1;
const MSG_WATERFALL_ROW = 2;
const MSG_SURVEY_SPECTRUM = 3;
const MSG_FM_SPECTRUM = 4;
// The FM analysis charts behind "Show charts": the audio waveform (one array,
// base header), the audio spectrum (range header, like the multiplex), and the
// RDS constellation (two arrays, i then q, like a spectrum's average/peak).
const MSG_FM_AUDIO = 5;
const MSG_FM_AUDIO_SPECTRUM = 6;
const MSG_FM_SCATTER = 7;
// The TETRA analysis charts: the phase-steps constellation (two arrays, x then
// y, like fm_scatter) and the repeats-within-a-slot profile (one array).
const MSG_TETRA_SCATTER = 8;
const MSG_TETRA_PROFILE = 9;
// The SRD analysis charts: the demodulated envelope and the discretised chips,
// one array each.
const MSG_SRD_ENVELOPE = 10;
const MSG_SRD_CHIPS = 11;
// The ADS-B analysis charts: the preamble-score landscape, the bit confidence,
// the frame magnitude envelope (one array each) and the bit-decision scatter
// (two arrays, margin then amplitude).
const MSG_ADSB_LANDSCAPE = 12;
const MSG_ADSB_CONFIDENCE = 13;
const MSG_ADSB_ENVELOPE = 14;
const MSG_ADSB_SCATTER = 15;
// The GSM analysis charts: the correlation landscape, the soft magnitudes and
// the phase trajectory (one array each) and the SCH constellation (two arrays).
const MSG_GSM_CORR = 16;
const MSG_GSM_SOFT = 17;
const MSG_GSM_PHASE = 18;
const MSG_GSM_SCATTER = 19;
// The LTE analysis charts: PSS correlation, SSS candidates, channel and port
// coherence (one array each) and the PBCH constellation (two arrays).
const MSG_LTE_PSS = 20;
const MSG_LTE_SSS = 21;
const MSG_LTE_CHANNEL = 22;
const MSG_LTE_PORTS = 23;
const MSG_LTE_SCATTER = 24;
// The Scope's magnitude (five figures, then the peaks) and scatter (i, q).
const MSG_MAGNITUDE = 25;
const MSG_SCATTER = 26;
// Sound: frames of left and right, 16-bit, behind their rate.
const MSG_FM_SOUND = 27;
// The 5G analysis charts: PSS, SSS candidates, channel and block index (one
// array each) and the broadcast's constellation (two arrays).
const MSG_NR_PSS = 28;
const MSG_NR_SSS = 29;
const MSG_NR_CHANNEL = 30;
const MSG_NR_INDEX = 31;
const MSG_NR_SCATTER = 32;
const NR_SERIES = { [MSG_NR_PSS]: 'nr_pss', [MSG_NR_SSS]: 'nr_sss',
                    [MSG_NR_CHANNEL]: 'nr_channel',
                    [MSG_NR_INDEX]: 'nr_index' };
// The WiFi charts: a frame's constellation, and its channel.
const MSG_WIFI_SCATTER = 33;
const MSG_WIFI_CHANNEL = 34;
const MAGNITUDE_FIGURES = 5;

function gsmCloud(data, bins, which) {
  const n = bins / 3;
  const x = 20, y = 20 + bins * 4;
  return { x: new Float32Array(data, x + which * n * 4, n),
           y: new Float32Array(data, y + which * n * 4, n),
           bit: new Float32Array(data, (which ? y : x) + 2 * n * 4, n) };
}

// Decodes one WebSocket message and returns a plain object naming its
// `kind`:
//   'state'           -- a JSON message, already parsed (`state`)
//   'stale'           -- a binary message stamped with a tuning_generation
//                        older than the caller's `latestGeneration`, or a
//                        spectrum or a waterfall row stamped with a newer one
//                        (ADR-0027) -- the caller still has to count it as
//                        declined, not silently drop it
//   'spectrum'         -- `average`, `peak`: Float32Array
//   'waterfall_row'    -- `row`: Float32Array, `at`: its timestamp
//   'survey_spectrum'  -- `lowerHz`, `upperHz`, `power`: Float32Array
//   'fm_spectrum'      -- the same three, the FM multiplex at baseband
//   'unknown'          -- a binary message of a type this reader does not
//                        name; still counted as received, drawn as nothing
//
// Every kind carries `bytes`, the size actually received, so a caller can
// roll up throughput without re-measuring `ev.data` itself. Nothing here
// reshapes a field for a view to read more conveniently -- render(state)
// (ticket 14, Phase 3) takes what this returns as-is.
function decodeMessage(ev, latestGeneration) {
  if (typeof ev.data === 'string') {
    return { kind: 'state', bytes: ev.data.length, state: JSON.parse(ev.data) };
  }
  const bytes = ev.data.byteLength;
  const view = new DataView(ev.data);
  const type = view.getUint8(1);
  const generation = view.getUint32(4, true);
  if (generation < latestGeneration) return { kind: 'stale', bytes: bytes };
  // And the other way about: the first block after a retune is sent just ahead
  // of the state that names its tuning. Drawn, it would sit at the frequencies
  // the receiver has left, and a waterfall keeps its rows through a retune.
  if (generation > latestGeneration
      && (type === MSG_SPECTRUM || type === MSG_WATERFALL_ROW))
    return { kind: 'stale', bytes: bytes };
  const bins = view.getUint32(16, true);
  if (type === MSG_SPECTRUM) {
    return {
      kind: 'spectrum', bytes: bytes,
      average: new Float32Array(ev.data, 20, bins),
      peak: new Float32Array(ev.data, 20 + bins * 4, bins),
    };
  }
  if (type === MSG_WATERFALL_ROW) {
    // `at` is the server's own clock, for asking about this row later.
    return { kind: 'waterfall_row', bytes: bytes,
             at: Number(view.getBigUint64(8, true)),
             row: new Float32Array(ev.data, 20, bins) };
  }
  if (type === MSG_MAGNITUDE) {
    const f = new Float32Array(ev.data, 20, MAGNITUDE_FIGURES);
    return { kind: 'magnitude', bytes: bytes,
             min: f[0], mean: f[1], max: f[2], physicalMax: f[3],
             durationMs: f[4],
             peaks: new Float32Array(ev.data, 20 + MAGNITUDE_FIGURES * 4,
                                     bins - MAGNITUDE_FIGURES) };
  }
  if (type === MSG_FM_SOUND) {
    return { kind: 'fm_sound', bytes: bytes, generation,
             rate: view.getFloat32(20, true),
             pcm: new Int16Array(ev.data, 24, bins * 2) };
  }
  if (type === MSG_SCATTER) {
    return { kind: 'scatter', bytes: bytes,
             i: new Float32Array(ev.data, 20, bins),
             q: new Float32Array(ev.data, 20 + bins * 4, bins) };
  }
  // The audio waveform: one float array on the base header, a time trace with
  // no frequency axis to carry.
  if (type === MSG_FM_AUDIO) {
    return { kind: 'fm_audio', bytes: bytes, wave: new Float32Array(ev.data, 20, bins) };
  }
  // The RDS constellation: two arrays, i then q, the same i-then-q layout a
  // spectrum uses for average-then-peak.
  if (type === MSG_FM_SCATTER) {
    return {
      kind: 'fm_scatter', bytes: bytes,
      i: new Float32Array(ev.data, 20, bins),
      q: new Float32Array(ev.data, 20 + bins * 4, bins),
    };
  }
  // The TETRA phase-steps constellation: two arrays, x then y.
  if (type === MSG_TETRA_SCATTER) {
    return {
      kind: 'tetra_scatter', bytes: bytes,
      x: new Float32Array(ev.data, 20, bins),
      y: new Float32Array(ev.data, 20 + bins * 4, bins),
    };
  }
  // The TETRA repeats-within-a-slot profile: one array.
  if (type === MSG_TETRA_PROFILE) {
    return { kind: 'tetra_profile', bytes: bytes,
             profile: new Float32Array(ev.data, 20, bins) };
  }
  // The SRD analysis charts: the envelope and the chips, one array each.
  if (type === MSG_SRD_ENVELOPE) {
    return { kind: 'srd_envelope', bytes: bytes,
             envelope: new Float32Array(ev.data, 20, bins) };
  }
  if (type === MSG_SRD_CHIPS) {
    return { kind: 'srd_chips', bytes: bytes,
             chips: new Float32Array(ev.data, 20, bins) };
  }
  // The ADS-B analysis charts: three one-array charts and one two-array
  // scatter (margin then amplitude).
  if (type === MSG_ADSB_LANDSCAPE) {
    return { kind: 'adsb_landscape', bytes: bytes,
             data: new Float32Array(ev.data, 20, bins) };
  }
  if (type === MSG_ADSB_CONFIDENCE) {
    return { kind: 'adsb_confidence', bytes: bytes,
             data: new Float32Array(ev.data, 20, bins) };
  }
  if (type === MSG_ADSB_ENVELOPE) {
    return { kind: 'adsb_envelope', bytes: bytes,
             data: new Float32Array(ev.data, 20, bins) };
  }
  if (type === MSG_ADSB_SCATTER) {
    return {
      kind: 'adsb_scatter', bytes: bytes,
      x: new Float32Array(ev.data, 20, bins),
      y: new Float32Array(ev.data, 20 + bins * 4, bins),
    };
  }
  // The GSM analysis charts: three one-array charts and the SCH constellation.
  if (type === MSG_GSM_CORR) {
    return { kind: 'gsm_corr', bytes: bytes,
             data: new Float32Array(ev.data, 20, bins) };
  }
  if (type === MSG_GSM_SOFT) {
    return { kind: 'gsm_soft', bytes: bytes,
             data: new Float32Array(ev.data, 20, bins) };
  }
  if (type === MSG_GSM_PHASE) {
    return { kind: 'gsm_phase', bytes: bytes,
             data: new Float32Array(ev.data, 20, bins) };
  }
  if (type === MSG_GSM_SCATTER) {
    return {
      kind: 'gsm_scatter', bytes: bytes,
      // Three runs in each array: differential, derotated, and their bits.
      differential: gsmCloud(ev.data, bins, 0),
      derotated: gsmCloud(ev.data, bins, 1),
    };
  }
  // The LTE analysis charts: four one-array charts and the PBCH constellation.
  if (type === MSG_LTE_PSS) {
    return { kind: 'lte_pss', bytes: bytes,
             data: new Float32Array(ev.data, 20, bins) };
  }
  if (type === MSG_LTE_SSS) {
    return { kind: 'lte_sss', bytes: bytes,
             data: new Float32Array(ev.data, 20, bins) };
  }
  if (type === MSG_LTE_CHANNEL) {
    return { kind: 'lte_channel', bytes: bytes,
             data: new Float32Array(ev.data, 20, bins) };
  }
  if (type === MSG_LTE_PORTS) {
    return { kind: 'lte_ports', bytes: bytes,
             data: new Float32Array(ev.data, 20, bins) };
  }
  if (type === MSG_LTE_SCATTER) {
    return {
      kind: 'lte_scatter', bytes: bytes,
      x: new Float32Array(ev.data, 20, bins),
      y: new Float32Array(ev.data, 20 + bins * 4, bins),
    };
  }
  if (NR_SERIES[type]) {
    return { kind: NR_SERIES[type], bytes: bytes,
             data: new Float32Array(ev.data, 20, bins) };
  }
  if (type === MSG_NR_SCATTER) {
    return {
      kind: 'nr_scatter', bytes: bytes,
      x: new Float32Array(ev.data, 20, bins),
      y: new Float32Array(ev.data, 20 + bins * 4, bins),
    };
  }
  if (type === MSG_WIFI_CHANNEL) {
    return { kind: 'wifi_channel', bytes: bytes,
             data: new Float32Array(ev.data, 20, bins) };
  }
  if (type === MSG_WIFI_SCATTER) {
    return {
      kind: 'wifi_scatter', bytes: bytes,
      x: new Float32Array(ev.data, 20, bins),
      y: new Float32Array(ev.data, 20 + bins * 4, bins),
    };
  }
  // The two range-header types (VIEWER_RANGE_HEADER_BYTES): an array whose
  // frequencies are its own rather than the receiver's, so it carries the
  // range it spans -- wherever a sweep walked, or the FM multiplex's
  // baseband. Same layout, so one branch decodes both and they differ only
  // in the `kind` whichever view is showing dispatches on.
  if (type === MSG_SURVEY_SPECTRUM || type === MSG_FM_SPECTRUM ||
      type === MSG_FM_AUDIO_SPECTRUM) {
    const kind = type === MSG_SURVEY_SPECTRUM ? 'survey_spectrum'
               : type === MSG_FM_SPECTRUM ? 'fm_spectrum'
               : 'fm_audio_spectrum';
    return {
      kind: kind,
      bytes: bytes,
      lowerHz: Number(view.getBigUint64(20, true)),
      upperHz: Number(view.getBigUint64(28, true)),
      power: new Float32Array(ev.data, 36, bins),
    };
  }
  return { kind: 'unknown', bytes: bytes };
}
