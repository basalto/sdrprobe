# sdrprobe architecture

One program over a receiver or capture, looked at from a browser: it acquires raw I/Q, surveys the
radio environment, shows one tuning four ways, recovers transmitted information
from several radio technologies, and calibrates the receiver's frequency error
against cellular references. RTL-SDR and SoapySDR are the live backends, and
capture playback is the other source.

For dump1090's internals — the acquisition conventions this program copies, and
the Mode S physical layer — see `dump1090-reference.md`. That source is not in
this repository.

## How to read the diagrams

An arrow means that the source calls, feeds, or adapts the target; it is not a
claim that every pair has a direct C include. Boxes with solid borders are
shipping modules. Dashed boxes name application adapters or an explicitly
recorded gap. The diagrams overlap on purpose: the first follows samples, the
next follows application control, and the remaining three expand the domain
and receiver relationships without one unreadable graph.

## Runtime and sample flow

```mermaid
flowchart LR
    rtl[RTL-SDR] --> br[backend_rtlsdr.c]
    file[Capture plus sidecar] --> bc[backend_capture.c]
    soapy[USRP and others] --> bs[backend_soapy.c]

    br --> backend[device_backend.h<br/>device_session]
    bc --> backend
    bs --> backend
    br --> profile[device_profile.h<br/>format, reach, gain, clock]
    bc --> profile

    backend --> acq[acquisition.c<br/>worker lifecycle]
    file --> acq
    profile --> acq
    acq --> slot[latest_block<br/>one overwriteable slot]
    acq --> ring[iq_ring.c<br/>retrospective raw I/Q]
    acq --> record[raw recording<br/>plus capture sidecar]

    slot -->|consume_latest| loop[viewer_session.c or block_loop.c<br/>serve loop or a scripted run's]
    profile --> frame[signal_frame.c<br/>one converted and measured block]
    loop --> frame
    frame --> probe[Probe measurements<br/>and survey]
    frame --> decoder[technology sessions<br/>and decoders]
    frame --> scope[Scope charts]

    probe --> models[view models<br/>plain data]
    decoder --> models
    scope --> models
    models --> link[viewer_message.c, viewer_link.c<br/>to the browser]
    probe --> text[text reports]
    decoder --> text
```

`acquisition` owns the worker, raw recording, retrospective IQ ring and the
single block slot. A live worker never waits for its reader: a slow loop drops
blocks rather than lagging (ADR-0002). Lossless publication is enabled only for
headless file playback, where dropping a block would change a scripted answer.
Recording and the IQ ring tee off before the lossy slot.

`signal_frame` owns one consumed block after conversion: centred I/Q,
magnitudes and their statistics, the optional DC-filtered spectrum input, the
transform, peak hold and readiness. Presentation chooses the transform size;
the module reports a geometry change instead of knowing what is on screen.

## Application control and presentation

```mermaid
flowchart TD
    main[app_main.c and options.c] --> source[open source and build device profile]
    source --> mode{command}

    mode -->|web| serve[viewer_session.c<br/>serve loop]
    mode -->|headless| headless[headless_run.c and survey_report.c<br/>a step and a report each]
    headless --> blockLoop[block_loop.c<br/>take, process, stop]

    browser[web/ in a browser] -->|Viewer command| command[viewer_command.c]
    command --> serve
    serve --> runtimes[*_runtime.c<br/>one per area]
    serve --> advance[frame_advance.c<br/>what each block advances]
    advance --> decodeView[decode_view.c<br/>a row for each decode view]
    decodeView --> runtimes

    runtimes --> surveySession[survey_session]
    runtimes --> startupSession[startup_session<br/>calibration]
    runtimes --> sessions[GSM, ADS-B, LTE,<br/>TETRA, FM and SRD sessions]

    surveySession --> models[*_view_model.c]
    sessions --> models
    models --> link[viewer_message.c, viewer_link.c]
    link -->|State update| browser

    headless --> surveySession
    headless --> startupSession
    headless --> sessions
    headless --> chain[lte_chain_analysis]
```

The browser is the only live presentation (ADR-0029). The page is embedded in
the binary; it is sent view models and sends commands back (ADR-0027). It lays
itself out and draws, and concludes nothing: a sentence or a verdict is in the
view model, where a check reaches it (ADR-0012).

Opening a tab is a command too. The server keeps `enum active_tab`
(`runtime/screen.h`), because what somebody is looking at decides which decoder
is worth running on a block.

The headless paths are peer adapters, not a second application architecture.
They consume the same survey, startup, technology-session and LTE-chain
modules, then print.

## Probe module relations

```mermaid
flowchart TD
    frame[signal_frame] --> generic[sdr_dsp<br/>generic primitives]
    frame --> measure[signal_probe<br/>sequence-free measurements]
    measure --> findings[signal_findings<br/>measured claims and refusals]

    frame --> survey[survey_session<br/>sweep, measure, confirm, watch]
    sweep[survey_sweep<br/>plan and fold] --> survey
    carriers[survey_carrier<br/>maxima into signals] --> survey
    confirm[survey_confirm<br/>six-look verdict] --> survey
    suspect[survey_suspect] --> survey
    origin[reading_origin and clock_chain] --> suspect
    plan[band_plan<br/>allocation lookup only] --> survey
    history[site_history<br/>receiver, site, antenna] <--> survey

    survey --> view[survey_runtime<br/>Viewer adapter]
    survey --> report[survey_report<br/>headless adapter]
    survey --> record[survey_record<br/>immutable finished meaning]
    record --> store[survey_store<br/>JSON adapter]
    record --> report

    frame --> startup[startup_session<br/>find and measure references]
    scan[gsm_scan_session<br/>over scan_plan] --> startup
    scan --> gsmScan[scan_runtime<br/>GSM view and Calibration tab]
    gate[calibration_gate<br/>source-homogeneous residuals] --> startup
    startup --> cal[calibration_runtime<br/>Start and the tab]
    gate --> drift[drift_check]
    startup --> startupView[startup_runtime<br/>Auto button]
    startup --> auto[headless auto calibration]
    cal --> install[installation<br/>one commit of setup facts]
    startup --> install
    install <--> config[config]
    install --> history

    ring[iq_ring] --> pick[signal_pick<br/>a stretch off the waterfall]
    pick --> analysis[signal_analysis]
    measure --> analysis
    findings --> analysis
```

The Probe context stops at measurements. `signal_probe` contains operations
that need no known sequence; `signal_findings` states only what those
measurements support. The band plan remains a frequency-to-allocation lookup,
never evidence that a carrier is the technology named by the allocation
(ADR-0015).

`survey_session` says where it wants the receiver tuned but never touches it;
the Viewer and headless adapters perform the retune and report the result.
`survey_record` fixes the meaning of a finished sweep before text or JSON sees
it. `startup_session` similarly decides the GSM-first, LTE-fallback reference
search while its adapters own acquisition and presentation (ADR-0024).

## Decoder module relations

```mermaid
flowchart TD
    frame[signal_frame<br/>centred I/Q] --> gsmS[gsm_session]
    frame --> adsbS[adsb_session]
    frame --> lteS[lte_session]
    frame --> tetraS[tetra_session]
    frame --> fmS[fm_session]
    frame --> srdV[srd_session]

    core[sdr_dsp<br/>shared primitives] --> gsmD[gsm_dsp<br/>FCCH and SCH]
    core --> adsbD[adsb_dsp<br/>Mode S frames and CPR]
    core --> lteD[lte_dsp<br/>cell search and PBCH soft bits]
    core --> tetraD[tetra_dsp<br/>carrier to dibits]
    core --> fmD[fm_dsp<br/>multiplex and RDS soft bits]
    core --> srdD[srd_dsp<br/>transmissions, OOK and 2-FSK]

    gsmD --> gsmS
    gsmB[gsm_bcch<br/>System Information] --> gsmS
    adsbD --> adsbS
    lteD --> lteS
    mib[lte_mib<br/>Master Information Block] --> lteS
    tetraD --> tetraS
    tetraSync[tetra_sync<br/>network information] --> tetraS
    fmD --> fmS
    fmD --> fmAudio[fm_runtime<br/>sound stream]
    rds[rds<br/>station information] --> fmS
    srdD --> srdV
    srdFrame[srd_frame<br/>full and repeat frames] --> srdV

    gsmS --> gsmA[gsm_view_model and headless decode]
    adsbS --> adsbA[adsb_view_model and headless decode]
    lteS --> lteA[lte_view_model and headless decode]
    tetraS --> tetraA[tetra_view_model and headless decode]
    fmS --> fmA[fm_view_model and headless decode]
    srdV --> srdA[srd_view_model and headless decode]

    frame --> chain[lte_chain_analysis<br/>public multi-cell walk]
    lteD --> chain
    mib --> chain
    lteRules[lte_confirm, lte_stats<br/>and repeat rule] --> chain
    chain --> live[--lte-chain adapter]
    chain --> probe[probe-lte-chain adapter]
```

Each technology exposes the operations its standard needs. There is no common
technology interface: the modules share dependency and testability boundaries,
not a function table (ADR-0023). Each has a stateful block session, used
by both the Viewer and headless adapters.

`lte_chain_analysis` is not the normal LTE session. It walks every identity on
a carrier and accumulates public evidence for live and capture diagnostics.
The white-box capture probe keeps private correlation landscapes and control
experiments outside that interface.

## Receiver control and ownership

```mermaid
flowchart LR
    owners[Survey, decode views,<br/>startup and calibration] --> helpers[runtime.h borrow helpers]
    helpers --> lease[receiver_lease<br/>LIFO snapshots and tokens]
    lease --> request[requested frequency and rate]

    request --> runtime[receiver_runtime<br/>checked transaction]
    applied[receiver_applied<br/>current frequency, rate, PPM] <--> runtime
    runtime --> stop[stop worker]
    stop --> apply[apply rate, PPM and tuning]
    apply --> flush[flush device pipeline]
    flush --> readback[read back applied state]
    readback --> start[restart worker]
    apply -. failure .-> rollback[restore old state and restart]
    flush -. failure .-> rollback
    readback -. failure .-> rollback
    start -. failure .-> rollback

    runtime --> backend[device_session<br/>backend vtable]
    runtime --> lifecycle[receiver_lifecycle<br/>acquisition stop and start]

    lease -->|restore while held| runtime
    lease -->|return and release| runtime
    lease -->|commit| keep[keep current tuning]
```

`receiver_runtime` owns no applied state: it performs the stop/apply/flush/
read-back/restart transaction over borrowed state and rolls back every partial
failure. Moving applied state behind it remains deliberately deferred until a
real UHD backend establishes which semantics transfer from RTL-SDR.

`receiver_lease` answers a different question: where a temporary owner must
put the receiver back. It is a strict LIFO stack of prior frequency/rate
snapshots. Out-of-order return changes neither hardware nor stack; a failed
restore leaves the token live and retryable. PPM is not leased, because a
calibration deliberately outlives the measurement. A claim also knows where its
owner left the receiver, so it can say whether somebody moved it, and can be
asked whether its owner is busy, which the drift re-check waits for. Commit means
"keep this tuning and release the claim"; the Survey tab's **Open waterfall**
is its canonical caller.

## Layers, and what each may know

**Source and receiver control** (`device_backend.h`, `backend_*.c`,
`device_profile.h`, `receiver_runtime.c`, `receiver_lease.h`) knows device
operations and applied settings, not charts or technology decodes. The backend
is a vtable because live and fixed capture sources have
different behavior. The profile is data because format, full scale, tuning
reach, gain and reference clock are facts rather than operations.

**Acquisition and frame assembly** (`acquisition.c`, `iq_ring.c`,
`signal_frame.c`) knows sample containers and blocks, not tabs. Acquisition
owns thread and continuity policy; `signal_frame` owns one converted block;
the IQ ring owns retrospective raw samples.

**Probe domain** (`signal_probe.c`, survey, calibration, installation and band
plan modules) measures signals without interpreting standardized transmitted
information. Its state machines do not touch a receiver or a file directly.

**Decoder domain** (technology DSP, message decoders and sessions) turns known
modulation into synchronization identities, symbols, bits, messages and audio.
It knows no application state. The FFT and estimators remain self-contained
(ADR-0003), and DSP/session checks link without librtlsdr.

**Application adapters** (`*_runtime.c`, `viewer_session.c`, `headless_run.c`,
`survey_report.c`) connect receiver, modules, persistence, input and output.
They may read `struct app`; that is their role.

**View models** (`src/model/`, filled by `*_view_model.c`) are plain data: what
a view shows. They depend on nothing above `tech/`, so a reader can take the
contract without the program (ADR-0028).

**Presentation** (`web/`) draws view models and turns gestures into commands.

**Persistence and diagnostics** (`config.c`, `installation.c`,
`site_history.c`, `survey_store.c`, `capture_sidecar.h`, `debug_log.c`) store
configuration and evidence. `installation_commit()` is the one writer for
installation facts; survey JSON and capture sidecars are adapters over records,
not owners of measurement meaning.

## State ownership

`struct app` is the application composition root. The runtimes share that one
record, so splitting them into files organizes coupling rather than making each
an independent module. The important difference from the old design is
that decisions and long-lived machines now sit in named, directly checked
objects inside or beside it.

| state | declared in | owns or delegates |
| --- | --- | --- |
| `device_session`, `device_profile` | backend/profile headers | source operations and receiver facts |
| `receiver_applied` | `receiver_runtime.h` | current frequency, sample rate and correction |
| `receiver_lease` | `receiver_lease.h` | nested temporary tuning ownership, and whether the receiver was moved or its owner is busy |
| `acquisition` | `acquisition.h` | worker, latest block, recording and IQ ring |
| `signal_frame` | `signal_frame.h` | one converted block and generic derived measurements |
| `survey_view` | `app.h` | fields, menus, selection, lease and `survey_session` |
| `scope_view` | `app.h` | transform size and what the charts are built from |
| `gsm_view` | `app.h` | inspected channel, controls, log and `gsm_session` |
| `adsb_view` | `app.h` | message presentation, trace selection and `adsb_session` |
| `lte_view` | `app.h` | band scan, controls, lease, statistics and `lte_session` |
| `tetra_view` | `app.h` | log and `tetra_session` |
| `fm_view` | `app.h` | scan, audio, controls, charts and `fm_session` |
| `srd_view` | `app.h` | controls, log and `srd_session` |
| `calibration`, `band_scan` | `app.h` | calibration/drift state and GSM reference scan |
| `installation`, `config`, `options` | their headers | setup identity, persisted choices and parsed command line |

Handoffs that genuinely cross screens remain in `struct app`: applied receiver
state, selected channels, calibration health, source labels, active tab and
process lifecycle. A field read only by its owner is not automatically
misplaced; a decision duplicated across adapters or made in the page is
the extraction signal.

## Two bounded contexts

`CONTEXT-MAP.md` splits the domain. The **Probe** context acquires, surveys and
measures signals, stopping before modulation is interpreted as transmitted
information. The **Decoder** context owns that interpretation, including
synchronisation identities, symbols and bits, messages, and audio (ADR-0021).
The vocabulary is enforced by glossaries with explicit `_Avoid_` lines: the
scatter view is never a "constellation" in Probe language, and a sample block
is never a "packet".

## Verifying changes

```
make check-touched     checks selected from the files changed
make check-dsp         hardware-free DSP checks, -lm only
make check-web-layout  the page in a real browser, at several sizes
make check-pipelines   assembled program over recorded captures
make check-signal-frame one converted and measured sample block
make check-survey-session sweep, confirmation, watch and measurement
make check-receiver-runtime receiver transitions and rollback
make check-lte-chain-analysis public LTE chain over both captures
make probe-gsm-chain   a walk through the SCH decode chain (diagnostic)
```

The DSP checks include two real captures. Those assertions matter more than
they look: the SCH decoder's field layout was wrong for months while every
synthetic test passed, because the test's encoder shared the decoder's mistake.
What caught it was checking the decode against something the code cannot
influence — the burst's own position in the capture. A check that only compares
the program against itself will agree with any consistent error.

## Decisions

`docs/adr/` records architectural decisions. The ones that constrain new work
most:

- **0002** the acquisition handoff is one overwriteable slot, not a queue
- **0003** the DSP is self-contained; no external DSP library
- **0004** calibration's stability gate needs a source-homogeneous residual buffer
- **0005** the rendering seam carries raw centred I/Q, not a reduced frame
- **0011** *superseded* — a soft-decision receiver was specified to fix the SCH
  frame number; the real fault was the field layout, and the measurement that
  rejected the proposed fix is recorded with it
- **0012** every decision the program makes is reachable by a check that needs
  no receiver and no person
- **0014** LTE runs on LTE's own 1.92 MS/s grid; what 0030 borrows is for one
  message
- **0015** the band plan is a lookup; a carrier inside an allocation has not
  thereby been identified
- **0018** calibration profiles identify both receiver and receiving site
- **0019** survey confirmation preserves intermittent as a third verdict
- **0020** Survey is a top-level tab while remaining part of Probe
- **0021** Decoder owns transmitted information, not only messages
- **0022** receiving setup history is keyed by receiver, site, and antenna
- **0023** technology DSP modules share boundaries, not a uniform interface
- **0027** the Viewer link carries derived state, not raw I/Q
- **0028** folders are link boundaries, and a layer includes only what is beneath
- **0029** the browser is the only live interface
- **0030** LTE borrows the whole-cell rate to read SIB1, and gives it back
