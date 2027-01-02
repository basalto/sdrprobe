// Every tab of the browser Viewer as a PNG, so a change that draws can be
// looked at.
//
//   node scripts/screens.mjs [--out DIR] [--size WxH] [--names "gsm lte"]
//   node scripts/screens.mjs --out DIR --tab fm --serve "--view fm ..."
//                            [--click ID,ID] [--wait SECONDS]
//
// Every recipe plays a capture rather than opening the receiver: a tab has to
// be checkable with no hardware, and a capture decodes the same way twice. The
// second form is for the state no recipe has; --serve is what the server is
// started with, so it can name a receiver or another capture.

import { mkdirSync, writeFileSync } from 'node:fs';
import { openViewer, sleep, stopChildren } from './viewer_browser.mjs';
import { PLANT_GPS } from './gps_planted.mjs';
import { PLANT_WIFI } from './wifi_planted.mjs';

const args = process.argv.slice(2);
const opt = (name, fallback) => {
  const i = args.indexOf(name);
  return i >= 0 && args[i + 1] !== undefined ? args[i + 1] : fallback;
};
const OUT = opt('--out', 'build/screens');
const [w, h] = opt('--size', '1400x900').split('x').map(Number);
const NAMES = opt('--names', '').split(' ').filter(Boolean);
const TAB = opt('--tab', '');
const servePort = Number(opt('--serve-port', 8940));
const debugPort = Number(opt('--debug-port', 9341));

// What each capture is played with, and the pictures taken from it: a name, a
// tab, what to click there, and how many seconds until it has something to
// show.
const GSM = '--file testfiles/gsm_arfcn_69.bin --arfcn 69';
const RECIPES = TAB ? [[opt('--serve', GSM), [
  [TAB, TAB, opt('--click', '').split(',').filter(Boolean),
   Number(opt('--wait', 6))],
]]] : [
  [GSM, [
    ['spectrum', 'scope', [], 10],
    ['magnitude', 'scope', ['scope-view-magnitude'], 2],
    ['scatter', 'scope', ['scope-view-scatter'], 2],
    ['survey', 'survey', [], 2],
    ['gsm', 'gsm', [], 8],
    ['gsm-charts', 'gsm', ['gsm-charts'], 4],
    ['settings', 'settings', [], 1],
    ['calibration', 'calibration', [], 5],
    ['help', 'gsm', ['help-open'], 1],
    // Last of these: what it shows is put there, and the server held off.
    ['gps', 'scope', [], 1, PLANT_GPS],
  ]],
  // Never over a live channel, and the recording in testfiles/ is one.
  [GSM, [
    ['wifi', 'scope', [], 1, PLANT_WIFI + `; document.getElementById(
      'wifi-networks').rows[2].click(); true`],
    ['wifi-charts', 'wifi', ['wifi-charts'], 1, '__wifi.charts(); true'],
  ]],
  ['--file testfiles/adsb_cpr_pair.bin --frequency 1090M', [
    ['adsb', 'adsb', [], 6],
    ['adsb-charts', 'adsb', ['adsb-charts'], 4],
  ]],
  ['--file testfiles/lte_b20_pci28.bin --earfcn 6200', [
    ['lte', 'lte', [], 8],
    ['lte-charts', 'lte', ['lte-charts'], 4],
  ]],
  ['--file testfiles/nr_n78_three_cells.bin --sample-rate 15360000 '
   + '--frequency 3619M', [
    ['nr', 'nr', ['nr-scan'], 5],
    ['nr-charts', 'nr', ['nr-charts'], 4],
  ]],
  ['--file testfiles/nr_n28_no_sib1.bin --sample-rate 7680000 '
   + '--frequency 760.95M', [
    ['nr-no-sib1', 'nr', ['nr-scan'], 5],
  ]],
  ['--file testfiles/fm_rds_tsf.bin --sample-rate 2048000 --frequency 89.5M', [
    ['fm', 'fm', [], 12],
    ['fm-charts', 'fm', ['fm-charts'], 4],
  ]],
  ['--file testfiles/tetra_cc17.bin --sample-rate 2000000', [
    ['tetra', 'tetra', [], 6],
    ['tetra-charts', 'tetra', ['tetra-charts'], 4],
  ]],
  ['--file testfiles/srd_remote_control_ook_a.bin --sample-rate 2000000 '
   + '--frequency 433.8M', [
    ['srd', 'srd', [], 8],
    ['srd-charts', 'srd', ['srd-charts'], 4],
  ]],
];

let failed = 0;
mkdirSync(OUT, { recursive: true });
for (const [serve, shots] of RECIPES) {
  const wanted = shots.filter(([name]) => !NAMES.length
                                          || NAMES.includes(name));
  if (!wanted.length) continue;
  try {
    const { cdp, evaluate } = await openViewer({
      serve: serve.split(' ').concat('--duration', '120'),
      size: { w, h }, servePort, debugPort });
    // The window's size is the browser's, tab strip and all; this is the page.
    await cdp.send('Emulation.setDeviceMetricsOverride',
                   { width: w, height: h, deviceScaleFactor: 1, mobile: false });
    for (const [name, tab, clicks, seconds, plant] of wanted) {
      await evaluate(`document.getElementById('tab-${tab}').click(); true`);
      await sleep(500);
      for (const id of clicks)
        await evaluate(`document.getElementById('${id}').click(); true`);
      if (plant) await evaluate(plant);
      await sleep(seconds * 1000);
      const shot = await cdp.send('Page.captureScreenshot', { format: 'png' });
      const path = `${OUT}/${name}.png`;
      writeFileSync(path, Buffer.from(shot.result.data, 'base64'));
      console.log(`  ${name.padEnd(16)} ${path}`);
    }
    cdp.ws.close();
  } catch (e) {
    failed = 1;
    console.log(`  ${wanted[0][0].padEnd(16)} FAILED: ${e.message}`);
  }
  stopChildren();
  await sleep(500);
}
process.exit(failed);
