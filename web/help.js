// The Help button: what the view that is up shows, and what its controls do.
//
// One entry is [name, text] or [name, text, ids]. The ids are the controls the
// entry is about, and `check-web-layout` holds both directions: every control
// of a view is in its help, and every control named here exists and carries
// that label. Nothing here is sent anywhere.
const helpFrequency = (drag) => ['A chart with a frequency axis', [
  ['Drag', drag],
  ['Shift and drag', 'picks a range and zooms to it. Escape drops it.'],
  ['Wheel', 'zooms on the pointer. A zoom changes what is drawn and never '
    + 'moves the receiver.'],
  ['Arrow keys', 'up and down zoom, left and right pan.'],
  ['+ and - keys', 'raise and lower the bottom of the scale: the level axis of '
    + 'a spectrum, the colours of a waterfall. Raise it to pick a carrier out '
    + 'of the noise.'],
  ['Pointer', 'the box beside it reads the frequency and the level there, and '
    + 'on a waterfall how long ago it was.'],
  ['0 key', 'goes back to the whole span and the starting scale.'],
]];
const HELP_FREQUENCY = helpFrequency('pans. A drag past the edge of what is '
  + 'being received retunes, where there is a receiver to move.');
// A swept range is a measurement already made: there is nothing past its edge.
const HELP_SWEPT = helpFrequency('pans, as far as the range that was swept.');

const HELP_WATERFALL = ['A waterfall', [
  ['Reading it', 'the newest row is at the top and the left edge is age in '
    + 'seconds. Blue is weak, white is strong. An upright stripe is a carrier '
    + 'that stays on, short dashes are bursts, a leaning stripe is a frequency '
    + 'that is moving. After a retune the older rows stay at their own '
    + 'frequencies, and are blank where they were not received.'],
  ['Right-click', 'on a signal opens a menu for that frequency and moment. '
    + 'Save Signal writes the two seconds around it to a file; Run Signal '
    + 'Report measures them first. The samples are taken when the menu opens, '
    + 'and the file is kept on the machine with the receiver.'],
]];

const HELP_RECORD = 'writes raw samples to a file on the machine with the '
  + 'receiver. The line under the tabs says how long it is and where it went. '
  + 'Retuning the receiver, or changing its settings, ends the recording there.';

const HELP = {
  scope: [
    ['Scope: the signal itself, before any decoding', [
      ['Magnitude', 'how strong the samples of one block are, over 65 ms at '
        + '2 MS/s. An even stripe is a quiet band, tall spikes are bursts, and '
        + 'a trace flat against its top is clipping: lower the gain in '
        + 'Settings. The line above the '
        + 'chart gives the noise, the signal and the room left before '
        + 'clipping, and its first word says whether that is enough.', 'scope-view-magnitude'],
      ['Spectrum', 'level against frequency, with the waterfall under it. Cyan '
        + 'is the average, orange the peak hold, which falls slowly so a burst '
        + 'can be seen after it has gone. A spike exactly in the middle is '
        + 'usually the receiver and not a signal.', 'scope-view-spectrum'],
      ['Scatter', 'I against Q for the last second. A round blob is noise, a '
        + 'ring is a signal of constant strength, a blob off centre is a DC '
        + 'offset, and a hard square edge is clipping. Nothing here has been '
        + 'demodulated.', 'scope-view-scatter'],
      ['centre, Tune', 'the frequency to receive, in MHz.',
        'scope-centre scope-tune'],
      ['start, end', 'the edges of what the spectrum and the waterfall show. '
        + 'They follow a zoom, and typing in one zooms, as far as what is '
        + 'being received. The receiver does not move.',
        'scope-start scope-end'],
      ['FFT ‹ ›', 'more points separate closer carriers and average less. It '
        + 'lasts for this run; Settings keeps it.',
        'scope-fft-down scope-fft-up'],
      ['scale − +', 'the same as the - and + keys. Magnitude and Scatter keep '
        + 'zero in place and move the top.',
        'scope-scale-down scope-scale-up'],
      ['Reset zoom', 'back to the whole span and the starting scale.',
        'scope-reset'],
    ]], HELP_FREQUENCY, HELP_WATERFALL],

  survey: [
    ['Survey: what is on a range wider than the receiver hears', [
      ['Range, dwell, Sweep, Sweep zoomed range', 'walks the receiver across the range and keeps '
        + 'the highest level heard at each frequency. The dwell is how long it '
        + 'listens at each step: a short one misses anything that transmits '
        + 'now and then. Zoomed in, it sweeps only what the chart shows, and '
        + 'the wider sweep can be put back; a range you type is swept as '
        + 'typed. The button stops a sweep that is running.',
        'survey-from survey-to survey-dwell survey-sweep'],
      ['Band…', 'fills the range and dwell from an allocation this receiver '
        + 'can reach.', 'survey-band'],
      ['Ask again', 'goes back to the candidates and listens to each one '
        + 'several times, to say which are really there. While it does, the '
        + 'button counts them and stops it.', 'survey-ask'],
      ['Watch', 'keeps sweeping and adds each sweep to the history of this '
        + 'site, so a signal that comes and goes shows as one.',
        'survey-watch'],
      ['site, antenna', 'where the receiver is and what it is listening with. '
        + 'Sweeps are only compared within one pair, so pick a name used '
        + 'before from the menu beside the field rather than spelling it '
        + 'again. A name is taken when you leave the field. Beside a site is '
        + 'the correction this receiver was given there.',
        'survey-site survey-site-menu survey-antenna survey-antenna-menu'],
      ['Save survey', 'writes the sweep to a file and adds it to the history. '
        + 'It needs a site.', 'survey-save'],
      ['Candidates', 'the peaks that stand clear of what is around them, in '
        + 'the chart and in the list. The mark says whether a peak looks like '
        + 'a signal, looks like the receiver itself, or turned out to be '
        + 'empty. Click one to tune to it and measure it. The keys n and p '
        + 'go to the next and the one before, and a is Ask again.'],
      ['Shaded bands', 'what each part of the range is set aside for, by the '
        + 'band plan. The two tints only tell neighbours apart.'],
      ['heard here', 'what the history of this site says of it: new, steady, '
        + 'on/off, or by hour when it follows the time of day. Along the foot '
        + 'of the chart a green triangle is new here, and a brown mark is '
        + 'something heard here before that this sweep did not hear.'],
      ['Scan this frequency', 'sweeps a few MHz around the selected '
        + 'candidate, in finer steps.', 'survey-around'],
      ['Back to the wider sweep', 'puts back the sweep that a narrower one '
        + 'replaced.', 'survey-back'],
      ['Open waterfall', 'tunes to the candidate and opens the Scope.',
        'survey-waterfall'],
      ['Button naming a decoder', 'offered where the band plan gives that '
        + 'frequency to something this program can decode. That is a lookup, '
        + 'not a detection.', 'survey-inspect'],
    ]], HELP_SWEPT],

  fm: [
    ['FM: broadcast stations and their RDS', [
      ['MHz, Tune', 'the station to receive.', 'fm-freq fm-tune'],
      ['Scan band', 'walks band II and lists the stations. Click a row to tune '
        + 'to it. The button stops a scan that is running.', 'fm-scan'],
      ['Marks on the waterfall', 'the stations a scan found: a bracket 150 kHz '
        + 'wide, which is what a station is given rather than what it was '
        + 'measured to use, and its name. The one tuned to is amber.'],
      ['Play', 'the station, on this computer, about a third of a second '
        + 'late. It stops when you leave the tab.', 'fm-play'],
      ['Show charts', 'swaps the table and the waterfall for the charts of the '
        + 'station: the multiplex, the audio, and the RDS symbols, timing and '
        + 'groups. The first and third are frequency charts, and their keys '
        + 'work on the one under the pointer.', 'fm-charts'],
      ['Signal', 'whether the 19 kHz pilot was found, and what follows from '
        + 'it. Stereo and RDS both need it.'],
      ['Where the decode stopped', 'read it from the top: the first count that '
        + 'stays at nothing is where the trouble is.'],
    ]], HELP_FREQUENCY, HELP_WATERFALL],

  gsm: [
    ['GSM: a cell, from its synchronisation bursts', [
      ['Scan', 'measures the power of every GSM 900 channel. The button stops '
        + 'a scan that is running.', 'gsm-rescan'],
      ['Channel chart', 'a bar for each channel. Green ones carry the tone a '
        + 'cell sends on its broadcast channel, so choose the strongest green '
        + 'bar and not the tallest. Click a bar to listen to it.'],
      ['Cell', 'whose cell it is, read from its broadcast. Channels used are '
        + 'the ones it lists as its own, which may leave out the one you are '
        + 'listening to. Neighbours are the channels it tells phones to watch.'],
      ['Back to scan', 'leaves the channel and shows the scan again.',
        'gsm-back'],
      ['Show burst charts', 'swaps the waterfall for the inside of one burst: '
        + 'where its training sequence matched, how sure each bit is, its '
        + 'phase, and its symbols. One sharp peak in the first chart means the '
        + 'burst was found; without it, trust nothing below.', 'gsm-charts'],
      ['Filter, FnCFO, Trellis', 'steps of the decode that can be turned off to '
        + 'see what each is worth: the channel filter, the fine frequency '
        + 'correction, and the trellis equaliser. They act on the receiver, so '
        + 'everybody watching sees the change.',
        'gsm-filter gsm-fncfo gsm-trellis'],
      ['Amp, Derot', 'how the symbol chart is drawn, on this page only. Amp '
        + 'keeps each symbol\'s strength instead of putting them all on a '
        + 'circle; Derot draws the symbols themselves instead of the step from '
        + 'one to the next.', 'gsm-amp gsm-derot'],
      ['Record 2 s', HELP_RECORD, 'gsm-record'],
    ]], HELP_FREQUENCY, HELP_WATERFALL],

  adsb: [
    ['ADS-B: messages from aircraft at 1090 MHz', [
      ['Retune to 1090 MHz', 'shown when the receiver is somewhere else.',
        'adsb-home'],
      ['The log', 'newest first, and every row passed its check. This page '
        + 'keeps the last 256, from when it was opened. ICAO is the '
        + 'address of the aircraft. A position needs two messages close '
        + 'together, so the first one waits for its partner. Click a row to '
        + 'find its mark on the waterfall.'],
      ['The counts above the log', 'nothing at all is a quiet band, the '
        + 'antenna or the tuning. Many starts of message and no messages is a '
        + 'signal received badly.'],
      ['Show charts', 'swaps the waterfall for the inside of one message: '
        + 'where it was found, how sure each bit is, its shape, and the bit '
        + 'decisions. It shows failed messages too, which the log cannot.',
        'adsb-charts'],
      ['Hold last good', 'keeps the last message that passed on the charts, to '
        + 'compare with.', 'adsb-hold'],
      ['Record 2 s', HELP_RECORD, 'adsb-record'],
    ]], HELP_FREQUENCY, HELP_WATERFALL],

  tetra: [
    ['TETRA: which network a carrier belongs to', [
      ['Lock', 'how much the carrier looks like TETRA. About 0.80 is a TETRA '
        + 'carrier, and empty spectrum stays under 0.04.'],
      ['The log', 'a row for each identity read, with the country and network '
        + 'codes. Click a row to highlight it.'],
      ['Show charts', 'swaps the waterfall for the phase steps, which should '
        + 'gather in four places, and for how much of each slot repeats.',
        'tetra-charts'],
    ]], HELP_FREQUENCY, HELP_WATERFALL],

  srd: [
    ['SRD: remote controls and sensors, 430 to 440 MHz', [
      ['< and >', 'move half of what the receiver hears at once, so a walk '
        + 'across the band misses nothing.', 'srd-down srd-up'],
      ['MHz, Tune', 'the frequency to receive.', 'srd-freq srd-tune'],
      ['Retune to 434 MHz', 'shown when the receiver is outside the band.',
        'srd-home'],
      ['The log', 'a row for each transmission. FULL and REPEAT are frames '
        + 'that were read; anything else was heard and not decoded. Click a '
        + 'row to tune to where it was heard and light its mark on the '
        + 'waterfall. Clicking the mark lights the row.'],
      ['Show charts', 'swaps the waterfall for the last transmission: its '
        + 'envelope, the chips it was cut into, and what it measured to.',
        'srd-charts'],
      ['Record', HELP_RECORD + ' The field beside it is the length, from 0.1 '
        + 'to 30 seconds.', 'srd-record srd-seconds'],
      ['Auto-save', 'writes each burst that was not decoded to a file as it is '
        + 'heard.', 'srd-autosave'],
    ]], HELP_FREQUENCY, HELP_WATERFALL],

  lte: [
    ['LTE: cells, and what they say about themselves', [
      ['Band buttons', 'the bands this receiver can reach. The lit one is what '
        + 'a scan walks.', 'lte-bands'],
      ['Scan band', 'tries every channel, the likely ones first, then looks '
        + 'again at what it found and drops what it cannot find twice. Last, it '
        + 'asks each cell left for its operator, tracking area code and cell '
        + 'identity, sampling faster for a moment. Click a row to tune to '
        + 'that cell. The button stops a scan that is running.',
        'lte-scan'],
      ['Cells here', 'every cell of this frequency whose broadcast has been '
        + 'read, looked for about once a second, the ones a stronger cell '
        + 'covers as well. Green is the one the panels are about. Click one to '
        + 'keep the panels on it, and again to go back to whichever is found '
        + 'first. A cell says whose it is once it has been shown.', 'lte-here'],
      ['Cell search', 'the cell identity, and how clearly its two '
        + 'synchronisation signals were found.'],
      ['Broadcast', 'what the cell says about itself. It is shown once two '
        + 'messages agree, because one can pass its check by chance.'],
      ['Read again', 'asks the cell once more whose it is: the operator, the '
        + 'tracking area code, the LTE cell identity, its band, and whether '
        + 'it is barred. That is read once for each cell. It needs the whole width '
        + 'of the cell, so the receiver samples faster for a moment and the '
        + 'measurements stop until it is done.', 'lte-again'],
      ['5G here', 'what the cell says about 5G. Offered means that it tells '
        + 'phones they may have 5G here, and not indicated that it does not '
        + 'say so, which is not the same as there being none. A frequency is '
        + 'one where it tells phones to look for 5G cells. Click it, here or in '
        + 'the scan list, to look there in the 5G tab, which leaves this cell.', 'lte-nr'],
      ['System information blocks', 'everything the cell sends to all phones, '
        + 'as SIB1 lists it: which message brings each block, how often, and '
        + 'what is in it. Blocks with the same message number come together. '
        + 'In LTE all of them are broadcast. A 5G cell may hold some back '
        + 'until a phone asks.', 'lte-blocks-rows'],
      ['Show charts', 'swaps the waterfall for the search itself: both '
        + 'synchronisation signals, the channel, the antennas and the '
        + 'broadcast symbols.', 'lte-charts'],
      ['Record 2 s', HELP_RECORD, 'lte-record'],
    ]], HELP_FREQUENCY, HELP_WATERFALL],

  nr: [
    ['5G: which cells there are, and whose', [
      ['Band', 'which band Scan walks. Only the ones this receiver reaches are '
        + 'here, and none for a recording.', 'nr-bands'],
      ['Scan band 78', 'listens at every place in the band where a cell may send '
        + 'its synchronisation block, 5 to 30 seconds in all. It asks again '
        + 'about a cell whose broadcast it could not read, and drops one that '
        + 'does not come back. Then it listens over a wider span for whose each '
        + 'cell is. The button stops a scan that is running, and what was '
        + 'found stays. A recording holds one tuning, so only that is looked '
        + 'at.', 'nr-scan'],
      ['Operator', 'the country and network codes the cell sends, or why there '
        + 'are none. A weak cell often says who it is only in some scans.'],
      ['TAC, cell identity', 'the tracking area code and the cell\'s own '
        + 'number in its network, which names one mast. A dash means they were '
        + 'not read, and none that the cell gives no TAC: phones use such a '
        + 'cell only beside another one. A cell shared by several networks '
        + 'may have one of each for each of them, in the order of the '
        + 'operators.'],
      ['PSS / SSS', 'how clearly its two synchronisation signals were found, '
        + 'from 0 to 1. Cells that share a frequency lower each other\'s.'],
      ['Broadcast', 'whether what the cell says about itself was read. One '
        + 'that was read is certain; one only heard came back when asked '
        + 'again.'],
      ['The panels beside the list', 'everything else known of one cell: how '
        + 'it is heard, and what it says. '
        + 'Click a row to choose which. The receiver goes there and measures '
        + 'it, after the scan if one is running. A recording has one tuning, '
        + 'and its cells are measured from that. Block index is which of the '
        + 'cell\'s directions was heard. The frame number is from when it was '
        + 'last read. A barred cell takes no phones, and the line below it '
        + 'says whether they may then try others on its frequency.'],
      ['Show charts', 'swaps the waterfall for what the last look at the cell '
        + 'found: its two synchronisation signals, the channel, which of its '
        + 'blocks was heard, and the symbols its broadcast came in.',
        'nr-charts'],
      ['Now, min, mean, max', 'of the cell the receiver is on, measured twice '
        + 'a second since you picked it. The level is of its reference signals '
        + 'against the most the receiver can take. A cell sends several blocks '
        + 'in different directions, and each arrives at its own level, so the '
        + 'level jumps when another one is heard best. Now is of the block named '
        + 'below, and min, mean and max are of every block heard.'],
      ['System information blocks', 'the other messages the cell has, as SIB1 '
        + 'lists them. Broadcast ones are being sent all the time. One on '
        + 'demand is sent only after a phone asks for it. Blocks with the same '
        + 'message number come together.', 'nr-blocks-rows'],
      ['SIB1', 'the message with the operator and the cell\'s number. The '
        + 'offset in the cell\'s broadcast says whether there is one. A cell '
        + 'without one is mostly used beside another, usually an LTE cell.'],
      ['Marks on the waterfall', 'the cells at that frequency, the strongest '
        + 'first. When a scan ends the receiver is left on the strongest '
        + 'cell, unless you moved it.'],
    ]], HELP_FREQUENCY, HELP_WATERFALL],

  settings: [
    ['Settings: how the receiver is set up', [
      ['PPM', 'the correction for this receiver\'s crystal, to a hundredth. '
        + 'Calibration measures it.', 'set-ppm'],
      ['Gain', 'too little hides weak signals and too much clips. Watch the '
        + 'room left before clipping, in the Scope\'s Magnitude.',
        'set-gain-down set-gain-up'],
      ['Scope resolution', 'the points in each transform, kept for the next '
        + 'run.', 'set-fft-down set-fft-up'],
      ['Remove DC spike', 'takes the receiver\'s own spike out of the spectrum '
        + 'and the waterfall. What is decoded is not touched.', 'set-dc'],
      ['Auto GSM drift check', 'measures the correction again from time to '
        + 'time, after a calibration on GSM. It retunes for a moment to do '
        + 'it. Not needed while a GPS is sending its pulse: that checks '
        + 'the correction all the time, and moves nothing.', 'set-drift'],
      ['Apply', 'nothing above takes effect until it is pressed. The table '
        + 'shows what is chosen beside what is in force.', 'set-apply'],
      ['Cancel', 'forgets what is chosen and not applied, a correction from '
        + 'Calibration included.', 'set-cancel'],
    ]]],

  calibration: [
    ['Calibration: how far out the receiver\'s crystal is', [
      ['Auto', 'finds a cell by itself, GSM first and then LTE, and measures '
        + 'against it. Then it measures against a second one, and offers '
        + 'nothing if the two disagree. The line at the top says which cells '
        + 'it used, or that there was no second one to check with. The '
        + 'channels it passed over are listed at the foot, with the reason.',
        'cal-auto'],
      ['GSM ARFCN, Measure', 'measures against the tone of a GSM cell on that '
        + 'channel.', 'cal-arfcn cal-gsm'],
      ['Scan GSM 900', 'finds the channels. Green ones carry the tone; click '
        + 'one to measure on it.', 'cal-scan-gsm'],
      ['LTE EARFCN, Measure', 'the same against an LTE cell.',
        'cal-earfcn cal-lte'],
      ['Scan band buttons', 'find LTE cells in that band. Click a row to '
        + 'measure on it.', 'cal-bands'],
      ['Measure on GPS', 'offered by a receiver with a GPS. Times the GPS\'s '
        + 'pulse, once a second, on the receiver\'s own clock, so it needs a '
        + 'fix and nothing on air.', 'cal-gps'],
      ['Stop', 'ends the measurement, the scan or the search.', 'cal-stop'],
      ['The waterfall', 'the carrier being measured. Green is where it should '
        + 'be and orange is where it was found: the gap is the error of the '
        + 'crystal, after the correction in use.'],
      ['Stage the suggestion', 'offered once the measurement has settled. It '
        + 'puts the correction in Settings, where Apply uses it and keeps it.',
        'cal-stage'],
      ['Claim', 'offered when this site has a correction saved before they '
        + 'named a receiver, and this receiver has none here. Take it only if '
        + 'it was measured with this receiver: it is used at once, and kept.',
        'cal-claim'],
    ]]],

  wifi: [
    ['WiFi: the networks and devices on one channel', [
      ['2.4 GHz, 5 GHz', 'the band that the channels are of and that Scan '
        + 'walks. At 5 GHz more of the traffic is wider than the channel heard '
        + 'here, so more of it is header not read. A wide network says who it '
        + 'is on one of its channels, and that is the one it is listed on.',
        'wifi-bands'],
      ['Channel', 'the one that is listened to. Going to another empties '
        + 'nothing: what was heard elsewhere stays in the lists. A recording '
        + 'holds one.', 'wifi-channel'],
      ['Scan', 'listens to each channel in turn, a little over half a second '
        + 'each, and comes back to the one you were on. It misses what is quiet '
        + 'for that long, so a second scan may find more.', 'wifi-scan'],
      ['Networks', 'each access point that was heard. One network with several '
        + 'of them has a row for each. CH is the channel it names, and not '
        + 'always the one it was heard on, since a strong one is heard from '
        + 'the channels beside it. Click one for the rest of what it says, and '
        + 'to go to its channel.'],
      ['hidden', 'the network keeps its name out of its beacons. Everything '
        + 'else about it is sent all the same.'],
      ['dBFS', 'the level against the most the receiver can take, so it '
        + 'compares what is heard here at this gain, and nothing else.'],
      ['Devices', 'those of the network you picked, then those that no frame '
        + 'tied to one. Sent is what the device sent, and got what was for it: '
        + 'much of what a device sends is in a format that is not read here.'],
      ['random', 'an address the device made up, as phones do, so the same '
        + 'phone may be here more than once and with another one tomorrow.'],
      ['Asked for', 'the names a device called out to see whether those '
        + 'networks are near. Most phones no longer say any.'],
      ['How busy the channel is', 'the share of the time that something was '
        + 'heard, by what it was, over the last seconds. Header not read is a '
        + 'frame of a newer format, which says only how long it lasts. Check '
        + 'failed is one that arrived damaged. No frame found is energy that '
        + 'no WiFi frame was read from, which is also what Bluetooth and '
        + 'microwave ovens look like.'],
      ['Frames', 'the last frames whose check passed, and those of a newer '
        + 'format without their addresses. What a frame carries past its header '
        + 'is never read, shown or kept, except what networks announce.'],
      ['Show charts', 'swaps the frames for how the last one arrived: its '
        + 'constellation, the channel it came through, and what became of '
        + 'everything that began like a frame.', 'wifi-charts'],
      ['Save frames', 'writes the last 500 frames to a pcap file in captures/, '
        + 'which Wireshark opens. It names other people\'s networks and '
        + 'devices, so think before you pass it on. It has their headers and '
        + 'nothing of what they carried. A recording of the samples is another '
        + 'matter: that holds everything that was sent.', 'wifi-save'],
    ]]],

  gps: [
    ['GPS: what the receiver\'s own GPS says', [
      ['GPS', 'this tab is here only for a receiver with a GPS. Opening it '
        + 'moves and stops nothing: a scan, a decoder or a calibration goes on '
        + 'behind it.'],
      ['Fix', 'whether the GPS has worked out where it is and what time it is, '
        + 'and for how long that has been so. Without one, nothing else it '
        + 'says is to be believed.'],
      ['Satellites in use, HDOP', 'how many satellites the fix is made from, '
        + 'and how well they are spread over the sky: under 2 is good, over 5 '
        + 'is poor.'],
      ['Crystal', 'how far the receiver\'s own crystal is from true, timed '
        + 'against the GPS\'s pulse over the last minute. The correction in '
        + 'force should be the same number.'],
      ['This computer', 'how far this computer\'s clock is from GPS time. It '
        + 'repeats to about 0.2 ms, and agreed with network time to within a '
        + 'millisecond.'],
      ['Show position', 'where the receiver is. Only this page is sent it, and '
        + 'only until you hide it, leave the tab or load the page again. A '
        + 'picture of the page with it shown says where you are.',
        'gps-position-show'],
      ['The charts', 'this run, up to a day, one reading every five seconds, '
        + 'kept whether or not this tab is open. A band of amber is a time '
        + 'without a fix. Point at a chart to read it.'],
    ]]],
};

const HELP_PAGE = ['Every tab', [
  ['Tabs', 'the receiver has one screen, so changing tab changes it for '
    + 'everybody connected. Help does not: it only covers this page.'],
  ['Keys', '1 to 9 open the tabs in the order they are in, s Settings, c '
    + 'Calibration, w WiFi, g GPS where there is one, and h this. Not while you are typing in a field.'],
  ['The line under the tabs', 'where the receiver is tuned, how fast it '
    + 'samples and its correction. A refusal is written below it in red.'],
  ['clock', 'on the same line, for a receiver that can say: what its frequency '
    + 'runs from, and whether its GPS has a fix and is sending its pulse once '
    + 'a second. A GPS with a fix does not correct the frequency by itself; '
    + 'the correction still does, and Calibration can measure it from the GPS.'],
  ['correction', 'at the top right: what the frequencies are corrected by, '
    + 'what it was measured against, and when that was last checked. Red means '
    + 'a check found it wrong by 2 ppm or more.'],
  ['link health', 'messages sent and lost on this connection. Losses mean this '
    + 'page or the network is too slow, and never hold up the receiver.'],
]];

let helpView = null;

function helpMarkup(view) {
  return '<div id="help-box" tabindex="-1"><button id="help-close">Close'
    + '</button>' + HELP[view.id].concat([HELP_PAGE]).map(([title, entries]) =>
      '<h2>' + escapeHtml(title) + '</h2><dl>' + entries.map(([name, text]) =>
        '<dt>' + escapeHtml(name) + '</dt><dd>' + escapeHtml(text) + '</dd>')
        .join('') + '</dl>').join('') + '</div>';
}

function openHelp(view) {
  const help = document.getElementById('help');

  helpView = view;
  help.innerHTML = helpMarkup(view);
  help.hidden = false;
  document.getElementById('help-close').onclick = closeHelp;
  document.getElementById('help-box').focus();
}

function closeHelp() {
  helpView = null;
  document.getElementById('help').hidden = true;
}

// The screen can change underneath, from another page or the server.
function followHelp(view) {
  if (helpView !== null && helpView !== view) openHelp(view);
}

function mountHelp(currentView) {
  document.getElementById('help-open').onclick = () => openHelp(currentView());
  document.getElementById('help').addEventListener('mousedown', (ev) => {
    if (ev.target.id === 'help') closeHelp();
  });
  // Before any chart: an arrow key scrolls the help, and must not pan the
  // chart behind it, which could retune.
  window.addEventListener('keydown', (ev) => {
    if (helpView === null) return;
    ev.stopImmediatePropagation();
    if (ev.key === 'Escape') closeHelp();
  }, true);
}
