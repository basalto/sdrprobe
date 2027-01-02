# -O3 rather than -O2, and the reason is one stage.
#
# Measured three times each, alternating so a drifting machine cannot fake it:
# the GSM SCH decode goes from 20.4/23.1/21.7 ms a block to 14.5/15.8/15.7,
# about 30% off the largest single stage in the program -- 33% of a 65.5 ms
# block down to 23%. Everything else moves within noise: the LTE cell search
# 9.75 to 10.03 ms, every cell on a carrier 20.07 to 20.56, the spectrum's 64
# transforms 4.44 to 4.55.
#
# Nothing was over budget at -O2, so this buys no capability today. What it
# buys is headroom, and headroom is not free here: ADR-0002 has a slow
# renderer *drop* blocks rather than lag, so a machine slower than this one
# loses decodes rather than falling behind, and the biggest stage is where
# that starts.
#
# No -ffast-math, and the whole suite passes at -O3 -- 16750 checks including
# every real-capture invariant: BSIC 59, LTE cell 32, TETRA colour codes 17
# and 32, RDS 0x8343, six ADS-B frames with a position. `make bench-dsp` is
# how to re-measure, and CFLAGS is overridable for anyone who would rather not.
CFLAGS?=-O3 -g -Wall -W $(shell pkg-config --cflags librtlsdr)
CFLAGS+=$(UHD_CFLAGS) $(SOAPY_CFLAGS)
LDLIBS+=$(shell pkg-config --libs librtlsdr) $(UHD_LIBS) $(SOAPY_LIBS) -lm
CC?=gcc

# UHD is optional, and the build works either way.
#
# A B210-class device is on order and its driver is a large C++ library. The
# repository has no CI, so `make check` on a machine that has never installed
# UHD is the gate for everyone; requiring it would make the gate unrunnable
# there. So: detect it, and compile the backend in only when it is found.
# `device_backend_uhd()` returns NULL in a build without it, which is why
# callers ask rather than testing a macro -- a binary built without UHD
# refuses a UHD device with a sentence instead of failing to link.
#
# **It defaults to 0 today, deliberately.** The adapter itself is not written
# -- the board has not arrived and C++ against an API nobody here can compile
# is exactly the plausible-and-wrong artifact this spec keeps producing -- so
# auto-detecting would break the build for anyone who happens to have UHD
# installed. Flip the default to the pkg-config probe on the line below when
# `backend_uhd.c` exists and compiles:
#
#     HAVE_UHD?=$(shell pkg-config --exists uhd && echo 1 || echo 0)
#
# `make HAVE_UHD=1` opts in meanwhile, which is how the adapter will be
# developed once there is something to develop against.
HAVE_UHD?=0
ifeq ($(HAVE_UHD),1)
UHD_CFLAGS=$(shell pkg-config --cflags uhd) -DHAVE_UHD=1
UHD_LIBS=$(shell pkg-config --libs uhd)
UHD_SRC=
else
UHD_CFLAGS=
UHD_LIBS=
UHD_SRC=
endif

# SoapySDR is optional on the same terms as UHD, and is how the attached B210
# clone is driven (ticket 07's one-C-API hedge: SoapyUHD over libuhd). Unlike
# UHD, its adapter *is* written and the app-side wiring (`--driver soapy`) has
# landed, so this detects it rather than defaulting off: a machine with
# SoapySDR builds it in, a machine without it builds the NULL-returning stub and
# the gate still runs. `device_backend_soapy()` returns NULL in a stub build, so
# a caller asks rather than testing a macro and the binary refuses
# `--driver soapy` with a sentence instead of failing to link. `make
# HAVE_SOAPY=0` forces it off.
HAVE_SOAPY?=$(shell pkg-config --exists SoapySDR && echo 1 || echo 0)
ifeq ($(HAVE_SOAPY),1)
SOAPY_CFLAGS=$(shell pkg-config --cflags SoapySDR) -DHAVE_SOAPY=1
SOAPY_LIBS=$(shell pkg-config --libs SoapySDR)
else
SOAPY_CFLAGS=
SOAPY_LIBS=
endif

# Commands are hidden so `make check` reads as a report rather than a wall of
# compiler lines. V=1 shows them again, which is what you want when a build
# fails rather than a check.
V?=0
Q_0=@
Q=$(Q_$(V))

SRC=src
# One -I, and every include names its layer: `#include "core/sdr_dsp.h"`
# (ADR-0028). It was seven -I flags for one commit, so the move itself was
# `git mv` and nothing else; this is the second half of that split.
#
# The point is that the boundary is visible where the dependency is
# *written*, not only in a folder listing -- a `runtime/` file reaching for
# `server/` says so on the line, and `check-layers` no longer has to map a
# basename to a folder to find it.
SRC_INC=-I$(SRC)
# What every diagnostic that takes a capture reads it through.
PROBE_HDR=scripts/probe_capture.h $(SRC)/runtime/acquisition.h $(SRC)/core/capture_sidecar.h \
	$(SRC)/core/device_profile.h $(SRC)/core/sdr_dsp.h
TESTS=tests
BUILD=build

# `make` with no target prints the list of targets rather than building.
#
# Ninety-five targets, and the one that used to be first is not the one most
# often wanted: a bare `make` built a binary, which is what `make all` and
# `make sdrprobe` still do, while what a newcomer to this repository needs is
# the name of the suite that covers their change. So the default goal is the
# list.
#
# It is generated rather than written down: `scripts/make_help.py` reads the
# `#:` line above each target, and describes a check with **its own suite's**
# `check_report()` sentence -- the same line the suite prints when it runs.
# A hand-kept list of sixty-eight checks is a caption that stops agreeing
# with the picture above it.
.DEFAULT_GOAL := help

#: [Build] every target, and what it is for -- what a bare `make` prints
help:
	$(Q)python3 scripts/make_help.py $(firstword $(MAKEFILE_LIST))

#: [Build] build ./sdrprobe
all: sdrprobe

LTE_SIB1_SRC=$(SRC)/tech/lte_sib1.c $(SRC)/tech/lte_control.c \
	$(SRC)/tech/lte_transport.c $(SRC)/tech/lte_turbo.c $(SRC)/tech/lte_dsp.c
LTE_SIB1_HDR=$(LTE_SIB1_SRC:.c=.h) $(SRC)/tech/si_schedule.h $(SRC)/tech/lte_block_code.h $(SRC)/tech/lte_gold.h $(SRC)/tech/lte_convolutional.h

# What is read out of LTE's system information, without the samples.
LTE_SI_SRC=$(SRC)/tech/lte_sib1_message.c $(SRC)/tech/lte_si_message.c \
	$(SRC)/tech/si_schedule.c
LTE_SI_HDR=$(LTE_SI_SRC:.c=.h) $(SRC)/tech/packed_bits.h

# A WiFi frame, from samples to what it says.
WIFI_SRC=$(SRC)/tech/wifi_stream.c $(SRC)/tech/wifi_ofdm.c \
	$(SRC)/tech/wifi_dsss.c $(SRC)/tech/wifi_frame.c \
	$(SRC)/tech/wifi_session.c $(SRC)/tech/wifi_scan_session.c \
	$(SRC)/tech/wifi_pcap.c
WIFI_HDR=$(WIFI_SRC:.c=.h) $(SRC)/tech/wifi_phy.h $(SRC)/tech/wifi_channel.h

DSP_SRC=$(WIFI_SRC) $(SRC)/tech/gsm_session.c $(SRC)/tech/gsm_scan_session.c $(SRC)/tech/tetra_session.c $(SRC)/tech/lte_session.c $(SRC)/tech/lte_measure.c $(SRC)/tech/lte_hold.c $(SRC)/tech/lte_remove.c $(SRC)/tech/lte_scan_session.c $(SRC)/tech/adsb_session.c $(SRC)/tech/fm_session.c $(SRC)/tech/fm_scan_session.c $(SRC)/tech/srd_session.c $(SRC)/core/signal_probe.c $(SRC)/core/sdr_dsp.c $(SRC)/tech/gsm_dsp.c $(SRC)/tech/gsm_bcch.c $(SRC)/tech/adsb_dsp.c \
	$(SRC)/tech/lte_dsp.c $(SRC)/tech/nr_dsp.c $(SRC)/tech/nr_mib.c \
	$(SRC)/tech/nr_polar.c $(SRC)/tech/nr_control.c $(SRC)/tech/nr_sib1.c \
	$(SRC)/tech/nr_ldpc.c $(SRC)/tech/nr_shared.c $(SRC)/tech/nr_sib1_message.c \
	$(SRC)/tech/nr_whose.c $(SRC)/tech/nr_scan_session.c $(SRC)/tech/lte_mib.c $(SRC)/tech/fm_dsp.c $(SRC)/tech/rds.c \
	$(SRC)/tech/tetra_dsp.c $(SRC)/tech/tetra_sync.c $(SRC)/tech/srd_dsp.c $(SRC)/tech/srd_frame.c \
	$(SRC)/tech/lte_sib1_session.c $(LTE_SI_SRC) \
	$(SRC)/tech/lte_sib1.c $(SRC)/tech/lte_control.c \
	$(SRC)/tech/lte_transport.c $(SRC)/tech/lte_turbo.c
#
# Every application source but main(), so a check can link them all.
CORE_SRC=$(SRC)/runtime/installation.c $(SRC)/runtime/backend_rtlsdr.c $(SRC)/runtime/backend_capture.c \
	$(SRC)/runtime/backend_uhd.c $(SRC)/runtime/backend_soapy.c \
	$(SRC)/runtime/acquisition.c $(SRC)/core/iq_ring.c $(SRC)/runtime/options.c \
	$(SRC)/runtime/config.c $(SRC)/runtime/site_history.c $(SRC)/runtime/survey_record.c \
	$(SRC)/tech/lte_chain_analysis.c $(SRC)/core/signal_frame.c $(SRC)/runtime/receiver_runtime.c \
	$(SRC)/runtime/frame_advance.c $(SRC)/runtime/decode_view.c $(SRC)/runtime/block_loop.c $(SRC)/runtime/app_runtime.c \
	$(SRC)/runtime/receiver_borrow.c $(SRC)/runtime/drift_check.c \
	$(SRC)/app/headless_run.c $(SRC)/app/decode_report.c $(SRC)/app/wifi_report.c $(SRC)/runtime/receiver_view_model.c $(SRC)/runtime/scope_view_model.c \
	$(SRC)/runtime/scope_charts.c \
	$(SRC)/runtime/survey_view_model.c $(SRC)/runtime/fm_view_model.c $(SRC)/runtime/gsm_view_model.c $(SRC)/runtime/adsb_view_model.c $(SRC)/runtime/tetra_view_model.c $(SRC)/runtime/srd_view_model.c $(SRC)/runtime/lte_view_model.c $(SRC)/runtime/nr_view_model.c $(SRC)/runtime/settings_view_model.c $(SRC)/runtime/settings_runtime.c $(SRC)/runtime/calibration_view_model.c $(SRC)/server/websocket.c \
	$(SRC)/server/viewer_link.c $(SRC)/server/viewer_message.c \
	$(SRC)/server/json_writer.c $(SRC)/server/viewer_models.c $(SRC)/server/viewer_session.c $(SRC)/runtime/fm_runtime.c \
	$(SRC)/runtime/gsm_runtime.c $(SRC)/runtime/adsb_runtime.c $(SRC)/runtime/tetra_runtime.c \
	$(SRC)/runtime/srd_runtime.c $(SRC)/runtime/lte_runtime.c \
	$(SRC)/runtime/lte_sib1_runtime.c $(SRC)/runtime/nr_runtime.c $(SRC)/runtime/wifi_runtime.c $(SRC)/runtime/wifi_listen.c $(SRC)/runtime/wifi_view_model.c $(SRC)/runtime/scope_runtime.c \
	$(SRC)/runtime/scan_runtime.c $(SRC)/runtime/calibration_runtime.c $(SRC)/runtime/calibration_reference.c $(SRC)/runtime/calibration_apply.c $(SRC)/runtime/gps_calibration.c $(SRC)/runtime/gps_runtime.c $(SRC)/runtime/gps_view_model.c $(SRC)/runtime/startup_runtime.c \
	$(SRC)/runtime/survey_runtime.c $(SRC)/runtime/survey_controls.c $(SRC)/runtime/survey_installation.c \
	$(SRC)/runtime/survey_handoff.c $(SRC)/core/band_plan.c \
	$(SRC)/runtime/decode_controls.c \
	$(SRC)/runtime/signal_analysis.c $(SRC)/runtime/signal_pick.c \
	$(SRC)/runtime/survey_report.c $(SRC)/runtime/survey_store.c $(SRC)/runtime/survey_session.c \
	$(SRC)/runtime/startup_session.c \
	$(SRC)/runtime/debug_log.c $(SRC)/server/process_cpu.c $(SRC)/server/viewer_command.c $(SRC)/server/browser.c
CORE_HDR=$(SRC)/core/hertz.h $(SRC)/server/viewer_models.h $(SRC)/model/wifi_view_model.h $(SRC)/runtime/wifi_listen.h $(SRC)/app/decode_report.h $(SRC)/app/wifi_report.h $(SRC)/core/ppm.h $(SRC)/model/si_list.h $(SRC)/runtime/options.h $(SRC)/runtime/config.h $(SRC)/core/reading_origin.h \
	$(SRC)/core/clock_chain.h $(SRC)/tech/lte_chain_analysis.h $(SRC)/core/survey_carrier.h \
	$(SRC)/core/survey_confirm.h $(SRC)/runtime/site_history.h $(SRC)/runtime/survey_store.h \
	$(SRC)/runtime/survey_record.h $(SRC)/core/signal_frame.h $(SRC)/runtime/receiver_runtime.h \
	$(SRC)/runtime/frame_advance.h $(SRC)/runtime/decode_view.h $(SRC)/runtime/block_loop.h $(SRC)/model/receiver_view_model.h $(SRC)/runtime/receiver_clock.h $(SRC)/runtime/gps_reference.h $(SRC)/runtime/gps_clock.h $(SRC)/runtime/gps_history.h $(SRC)/core/nmea.h $(SRC)/model/gps_view_model.h $(SRC)/model/scope_view_model.h $(SRC)/model/scope_charts.h \
	$(SRC)/model/survey_view_model.h $(SRC)/model/band_plan_view.h $(SRC)/model/site_seen.h $(SRC)/model/survey_tuning.h \
	$(SRC)/model/fm_view_model.h $(SRC)/model/gsm_view_model.h $(SRC)/model/adsb_view_model.h $(SRC)/model/tetra_view_model.h $(SRC)/model/srd_view_model.h $(SRC)/model/lte_view_model.h $(SRC)/model/nr_view_model.h $(SRC)/model/settings_view_model.h $(SRC)/model/calibration_view_model.h $(SRC)/runtime/runtime.h $(SRC)/server/websocket.h \
	$(SRC)/server/viewer_link.h $(SRC)/server/viewer_message.h \
	$(SRC)/server/viewer_stream.h $(SRC)/server/json_writer.h \
	$(SRC)/server/wire_bytes.h $(SRC)/server/viewer_session.h $(SRC)/server/loop_watch.h $(SRC)/server/process_cpu.h \
	$(SRC)/server/viewer_command.h $(SRC)/tech/srd_session.h $(SRC)/server/browser.h \
	$(SRC)/core/survey_sweep.h \
	$(SRC)/runtime/survey_session.h $(SRC)/runtime/startup_session.h $(SRC)/core/survey_suspect.h \
	$(SRC)/core/reading_origin.h $(SRC)/core/clock_chain.h $(SRC)/core/band_plan.h \
	$(SRC)/runtime/calibration_gate.h $(SRC)/tech/scan_plan.h $(SRC)/tech/gsm_scan_session.h $(SRC)/tech/adsb_analysis.h \
	$(SRC)/tech/gsm_continuity.h $(SRC)/runtime/screen.h \
	$(SRC)/tech/srd_log.h $(SRC)/runtime/debug_log.h $(SRC)/runtime/receiver_lease.h \
	$(SRC)/core/device_profile.h $(SRC)/runtime/signal_analysis.h $(SRC)/runtime/signal_pick.h $(SRC)/model/signal_report.h $(SRC)/runtime/installation.h \
	$(SRC)/core/capture_sidecar.h $(SRC)/runtime/device_backend.h $(SRC)/runtime/app.h \
	$(SRC)/runtime/stream_gate.h \
	$(SRC)/runtime/version.h $(SRC)/tech/lte_stats.h $(SRC)/tech/lte_confirm.h \
	$(SRC)/tech/lte_findings.h $(SRC)/tech/fm_scan.h $(SRC)/tech/fm_scan_session.h $(SRC)/core/iq_ring.h \
	$(SRC)/core/survey_bands.h $(SRC)/model/survey_mark.h $(SRC)/runtime/acquisition.h
DSP_HDR=$(WIFI_HDR) $(SRC)/tech/packed_bits.h $(SRC)/tech/si_schedule.h $(SRC)/tech/lte_si_message.h $(SRC)/tech/lte_remove.h $(SRC)/tech/lte_block_code.h $(SRC)/tech/lte_sib1_session.h $(SRC)/tech/lte_sib1_message.h \
	$(SRC)/tech/lte_sib1.h $(SRC)/tech/lte_control.h \
	$(SRC)/tech/lte_transport.h $(SRC)/tech/lte_turbo.h \
	$(SRC)/tech/gsm_session.h $(SRC)/tech/tetra_session.h $(SRC)/tech/lte_session.h $(SRC)/tech/lte_measure.h $(SRC)/tech/lte_hold.h $(SRC)/tech/adsb_session.h $(SRC)/tech/fm_session.h $(SRC)/core/device_profile.h $(SRC)/core/signal_probe.h $(SRC)/core/signal_findings.h $(SRC)/core/sdr_dsp.h $(SRC)/tech/gsm_dsp.h $(SRC)/tech/gsm_bcch.h $(SRC)/tech/adsb_dsp.h \
	$(SRC)/tech/lte_dsp.h $(SRC)/tech/lte_mib.h $(SRC)/tech/lte_gold.h $(SRC)/tech/lte_convolutional.h $(SRC)/tech/lte_scan.h $(SRC)/tech/lte_scan_session.h $(SRC)/tech/nr_dsp.h $(SRC)/tech/nr_mib.h $(SRC)/tech/nr_scan.h $(SRC)/tech/nr_scan_session.h $(SRC)/tech/nr_watch.h \
	$(SRC)/tech/nr_polar.h $(SRC)/tech/nr_control.h $(SRC)/tech/nr_sib1.h $(SRC)/tech/nr_whose.h \
	$(SRC)/tech/nr_ldpc.h $(SRC)/tech/nr_shared.h $(SRC)/tech/nr_sib1_message.h \
	$(SRC)/tech/fm_dsp.h $(SRC)/tech/rds.h $(SRC)/tech/tetra_dsp.h $(SRC)/tech/tetra_sync.h \
	$(SRC)/tech/srd_dsp.h $(SRC)/tech/srd_frame.h $(SRC)/tech/srd_record.h

# The Viewer page (tickets 13 and 14): a person edits these,
# `scripts/embed_web.py` turns them into the C string `viewer_link.c`
# links in. The concatenation order is a decision -- lib/ before wire.js
# before views/ before viewer.js -- stated once, in the script's own
# `JS_ORDER`, and not implied by a directory listing; `--list` asks the
# script for that same file set so this prerequisite can't drift from it
# the way a second, hand-kept copy could.
WEB_HTML=web/viewer.html
WEB_SRC=$(shell python3 scripts/embed_web.py --list $(WEB_HTML))

# `build/` and not `src/`, per ticket 13: it keeps `src/` free of generated
# files and keeps the `MISSING:` audit in CLAUDE.md (every header must be in
# CORE_HDR) meaning what it says, at the cost of this -I on every compile
# that reaches `viewer_link.c`.
WEB_CFLAGS=-I$(BUILD)

# Viewport sizes check-web-layout measures the browser page at: an ordinary
# one, and a short one, which is where a view runs out of room -- Calibration
# lost its last controls at 600 pixels and only the ordinary size was looked
# at. Pass a comma-separated list to sweep more.
WEB_SIZES?=1400x900,1024x600

# A real prerequisite, not a convention -- CLAUDE.md records `version.h`
# sitting outside APP_HDR as the shape of fault this guards against: "the
# header says one version, `make` reports nothing to do, and the binary
# keeps claiming" the page it was last built from.
$(BUILD)/viewer_page.h: scripts/embed_web.py $(WEB_SRC)
	@mkdir -p $(BUILD)
	$(Q)printf '  gen %s\n' $@
	$(Q)python3 scripts/embed_web.py $(WEB_HTML) $@

#: [Build] build ./sdrprobe: the browser Viewer and headless (needs librtlsdr)
sdrprobe: $(SRC)/app/app_main.c $(CORE_SRC) $(CORE_HDR) $(DSP_SRC) $(DSP_HDR) \
		$(BUILD)/viewer_page.h
	$(Q)printf '  cc  %s\n' $@
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) $(WEB_CFLAGS) -pthread \
		-o $@ $(SRC)/app/app_main.c $(CORE_SRC) $(DSP_SRC) \
		$(LDFLAGS) $(LDLIBS) -pthread

# Folders are link boundaries (ADR-0028): core -> tech -> model -> runtime
# -> server -> app, and a layer may include only what is beneath it.
#: [Checks] a layer includes only what is beneath it (ADR-0028)
check-layers: $(wildcard $(SRC)/*/*.c) $(wildcard $(SRC)/*/*.h) \
		scripts/layer_audit.py
	$(Q)CHECK_TALLY=$(CHECK_TALLY) python3 scripts/layer_audit.py $(SRC)

# The program runs on a box beside an antenna with no graphics stack, and the
# browser does the drawing (ADR-0029). Asked of the binary that ships.
#: [Checks] ./sdrprobe needs no graphics library
check-no-graphics: sdrprobe
	$(Q)./sdrprobe --version > /dev/null
	$(Q)if ldd ./sdrprobe | grep -iE 'raylib|libGL|libX11|wayland'; then \
		echo "  FAIL  ./sdrprobe links the graphics libraries above"; \
		exit 1; \
	fi
	$(Q)printf '  %-56s %5d checks   ok\n' \
		"./sdrprobe needs no graphics library" 2
	$(Q)if [ -n "$$CHECK_TALLY" ]; then echo "2 0" >> "$$CHECK_TALLY"; fi

# Per-technology hardware-free DSP checks. Each technology's checks build and
# run in isolation so they are easy to inspect and extend; check-dsp runs all.
# Test sources live in $(TESTS)/ and include the DSP headers from $(SRC)/.
check-receiver-runtime: $(TESTS)/receiver_runtime_test.c $(TESTS)/check.h \
		$(TESTS)/fake_backend.c $(TESTS)/fake_backend.h \
		$(SRC)/runtime/receiver_runtime.c $(SRC)/runtime/receiver_runtime.h \
		$(SRC)/runtime/device_backend.h $(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) \
		-o $(BUILD)/receiver_runtime_test \
		$(TESTS)/receiver_runtime_test.c $(TESTS)/fake_backend.c \
		$(SRC)/runtime/receiver_runtime.c -lm
	$(Q)./$(BUILD)/receiver_runtime_test

# The per-block dispatch, with every callee faked -- see the file comment.
# When each stream is due, over the stream table: no sockets, no view models.
check-viewer-session: $(TESTS)/viewer_session_test.c $(TESTS)/check.h \
		$(SRC)/server/viewer_session.h $(SRC)/server/viewer_stream.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) \
		-o $(BUILD)/viewer_session_test \
		$(TESTS)/viewer_session_test.c -lm
	$(Q)./$(BUILD)/viewer_session_test

check-loop-watch: $(TESTS)/loop_watch_test.c $(TESTS)/check.h \
		$(SRC)/server/loop_watch.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) -o $(BUILD)/loop_watch_test \
		$(TESTS)/loop_watch_test.c -lm
	$(Q)./$(BUILD)/loop_watch_test

# The loop under every scripted run, over a made-up source.
check-block-loop: $(TESTS)/block_loop_test.c $(TESTS)/check.h \
		$(SRC)/runtime/block_loop.c $(SRC)/runtime/block_loop.h $(SRC)/runtime/app.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) -o $(BUILD)/block_loop_test \
		$(TESTS)/block_loop_test.c $(SRC)/runtime/block_loop.c -lm
	$(Q)./$(BUILD)/block_loop_test

# Every scripted run, whole, over a receiver that fails or refuses: what each
# reports and what it exits with. It links the program but its server, at -O0
# because building that is most of what this costs.
check-scripted-runs: $(TESTS)/scripted_runs_test.c $(TESTS)/check.h \
		$(TESTS)/fake_backend.c $(TESTS)/fake_backend.h \
		$(CORE_SRC) $(CORE_HDR) $(DSP_SRC) $(DSP_HDR)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) -O0 -Wno-format-truncation $(SRC_INC) -I$(TESTS) -pthread \
		-o $(BUILD)/scripted_runs_test \
		$(TESTS)/scripted_runs_test.c $(TESTS)/fake_backend.c \
		$(filter-out $(SRC)/server/%,$(CORE_SRC)) $(DSP_SRC) \
		$(LDFLAGS) $(LDLIBS) -pthread
	$(Q)./$(BUILD)/scripted_runs_test

check-frame-advance: $(TESTS)/frame_advance_test.c $(TESTS)/check.h \
		$(SRC)/runtime/fm_runtime.c $(SRC)/tech/fm_session.c $(SRC)/tech/fm_scan_session.c $(SRC)/tech/fm_dsp.c \
		$(SRC)/tech/rds.c $(SRC)/core/sdr_dsp.c $(SRC)/runtime/debug_log.c \
		$(SRC)/runtime/frame_advance.c $(SRC)/runtime/frame_advance.h $(SRC)/runtime/app.h \
		$(SRC)/runtime/decode_view.c $(SRC)/runtime/decode_view.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) \
		-o $(BUILD)/frame_advance_test \
		$(TESTS)/frame_advance_test.c $(SRC)/runtime/frame_advance.c $(SRC)/runtime/decode_view.c \
		$(SRC)/runtime/fm_runtime.c $(SRC)/tech/fm_session.c $(SRC)/tech/fm_scan_session.c $(SRC)/tech/fm_dsp.c \
		$(SRC)/tech/rds.c $(SRC)/core/sdr_dsp.c $(SRC)/runtime/debug_log.c -lm
	$(Q)./$(BUILD)/frame_advance_test

# The Scope's view model, built from known inputs -- see the file comment
# in scope_view_model.h for what stays view-owned and why.
check-scope-view-model: $(TESTS)/scope_view_model_test.c $(TESTS)/check.h \
		$(SRC)/runtime/scope_view_model.c $(SRC)/model/scope_view_model.h \
		$(SRC)/runtime/scope_charts.c $(SRC)/model/scope_charts.h \
		$(SRC)/core/sdr_dsp.c $(SRC)/core/sdr_dsp.h \
		$(SRC)/runtime/receiver_view_model.c $(SRC)/model/receiver_view_model.h $(SRC)/runtime/app.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) \
		-o $(BUILD)/scope_view_model_test \
		$(TESTS)/scope_view_model_test.c $(SRC)/runtime/scope_view_model.c \
		$(SRC)/runtime/scope_charts.c $(SRC)/core/sdr_dsp.c \
		$(SRC)/runtime/receiver_view_model.c -lm
	$(Q)./$(BUILD)/scope_view_model_test

# The shell's half of what a Viewer is told -- the screen's name and the
# applied tuning -- which was six fields on the Scope's chart model until
# `.scratch/layer-boundaries/issues/03-*` item 4. No sample block and no
# scatter history: two plain structs in, one out, and `-lm` alone.
check-receiver-view-model: $(TESTS)/receiver_view_model_test.c $(TESTS)/check.h \
		$(SRC)/runtime/receiver_clock.h $(SRC)/core/nmea.h $(SRC)/runtime/device_backend.h \
		$(SRC)/runtime/receiver_view_model.c $(SRC)/model/receiver_view_model.h $(SRC)/runtime/app.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) \
		-o $(BUILD)/receiver_view_model_test \
		$(TESTS)/receiver_view_model_test.c $(SRC)/runtime/receiver_view_model.c -lm
	$(Q)./$(BUILD)/receiver_view_model_test

# The GPS tab, from the sentences to the lines and the charts, with no GPS.
check-gps-view: $(TESTS)/gps_view_test.c $(TESTS)/check.h \
		$(TESTS)/fake_backend.c $(TESTS)/fake_backend.h \
		$(SRC)/runtime/gps_runtime.c $(SRC)/runtime/gps_view_model.c \
		$(CORE_HDR) $(DSP_HDR)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) \
		-o $(BUILD)/gps_view_test $(TESTS)/gps_view_test.c \
		$(TESTS)/fake_backend.c $(SRC)/runtime/gps_runtime.c \
		$(SRC)/runtime/gps_view_model.c -lm
	$(Q)./$(BUILD)/gps_view_test

# The survey's candidate view model, built from known inputs -- see the file
# comment in survey_view_model.h for the two drawings' duplicated decision it
# replaces.
check-survey-view-model: $(TESTS)/survey_view_model_test.c $(TESTS)/check.h \
		$(SRC)/runtime/survey_view_model.c $(SRC)/model/survey_view_model.h \
		$(SRC)/model/band_plan_view.h $(SRC)/runtime/survey_session.c $(SRC)/runtime/survey_session.h \
		$(SRC)/runtime/site_history.c $(SRC)/core/band_plan.c \
		$(SRC)/runtime/installation.h $(SRC)/runtime/config.h \
		$(SRC)/core/signal_probe.c $(SRC)/core/sdr_dsp.c
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) \
		-o $(BUILD)/survey_view_model_test \
		$(TESTS)/survey_view_model_test.c $(SRC)/runtime/survey_view_model.c \
		$(SRC)/runtime/survey_session.c $(SRC)/runtime/site_history.c \
		$(SRC)/core/band_plan.c $(SRC)/core/signal_probe.c $(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/survey_view_model_test

# The FM view's model, built from known inputs -- most of it the funnel's
# closing sentence, which is the one thing in that view a drawing used to
# decide for itself (ADR-0012).
# What the GSM screen says -- four SCH sentences and three BCCH ones, chosen
# inside `DrawText` calls until `web-visualization/07`. Two plain structs in,
# so `-lm` alone; no `struct app`.
#: [Checks] Calibration's source, gate clause and references
check-calibration-view-model: $(TESTS)/calibration_view_model_test.c \
		$(TESTS)/check.h $(SRC)/runtime/calibration_view_model.c \
		$(SRC)/model/calibration_view_model.h $(SRC)/runtime/app.h \
		$(SRC)/runtime/calibration_gate.h $(SRC)/runtime/startup_session.h \
		$(SRC)/core/ppm.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) \
		-o $(BUILD)/calibration_view_model_test \
		$(TESTS)/calibration_view_model_test.c \
		$(SRC)/runtime/calibration_view_model.c -lm
	$(Q)./$(BUILD)/calibration_view_model_test

#: [Checks] the Settings panel's staged set against what is applied
check-settings-view-model: $(TESTS)/settings_view_model_test.c $(TESTS)/check.h \
		$(SRC)/runtime/settings_view_model.c \
		$(SRC)/model/settings_view_model.h $(SRC)/runtime/app.h \
		$(SRC)/core/ppm.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) \
		-o $(BUILD)/settings_view_model_test \
		$(TESTS)/settings_view_model_test.c \
		$(SRC)/runtime/settings_view_model.c $(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/settings_view_model_test

# Pressing Apply, from the staged set to the configuration on disk, over a
# fake receiver and in a configuration directory of its own.
#: [Checks] applying Settings: what is measured is saved and what is typed is not
check-settings-apply: $(TESTS)/settings_apply_test.c $(TESTS)/check.h \
		$(TESTS)/fake_backend.c $(TESTS)/fake_backend.h \
		$(SRC)/runtime/settings_runtime.c $(SRC)/runtime/calibration_apply.c \
		$(SRC)/runtime/drift_check.c $(SRC)/runtime/receiver_borrow.c \
		$(SRC)/runtime/receiver_runtime.c $(SRC)/runtime/installation.c \
		$(SRC)/runtime/config.c $(SRC)/runtime/site_history.c \
		$(SRC)/runtime/options.c $(SRC)/runtime/debug_log.c \
		$(SRC)/core/signal_frame.c $(SRC)/core/sdr_dsp.c \
		$(SRC)/tech/gsm_dsp.c $(SRC)/runtime/app.h $(SRC)/runtime/runtime.h \
		$(SRC)/runtime/receiver_lease.h $(SRC)/runtime/calibration_gate.h $(SRC)/model/settings_view_model.h \
		$(SRC)/runtime/installation.h $(SRC)/runtime/config.h \
		$(SRC)/core/ppm.h $(SRC)/runtime/gps_reference.h \
		$(SRC)/runtime/receiver_clock.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) \
		-o $(BUILD)/settings_apply_test \
		$(TESTS)/settings_apply_test.c $(TESTS)/fake_backend.c \
		$(SRC)/runtime/settings_runtime.c $(SRC)/runtime/calibration_apply.c \
		$(SRC)/runtime/drift_check.c $(SRC)/runtime/receiver_borrow.c \
		$(SRC)/runtime/receiver_runtime.c $(SRC)/runtime/installation.c \
		$(SRC)/runtime/config.c $(SRC)/runtime/site_history.c \
		$(SRC)/runtime/options.c $(SRC)/runtime/debug_log.c \
		$(SRC)/core/signal_frame.c $(SRC)/core/sdr_dsp.c \
		$(SRC)/tech/gsm_dsp.c -lm
	$(Q)./$(BUILD)/settings_apply_test

#: [Checks] the LTE screen's cell, statistics, broadcast and findings
check-lte-view-model: $(TESTS)/lte_view_model_test.c $(TESTS)/check.h \
		$(SRC)/runtime/lte_view_model.c $(SRC)/model/lte_view_model.h \
		$(SRC)/runtime/app.h $(SRC)/tech/lte_sib1_session.c \
		$(SRC)/model/si_list.h $(SRC)/tech/nr_scan.h $(SRC)/tech/nr_scan_session.h \
		$(LTE_SI_SRC) $(LTE_SI_HDR) $(LTE_SIB1_SRC) $(LTE_SIB1_HDR)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) \
		-o $(BUILD)/lte_view_model_test \
		$(TESTS)/lte_view_model_test.c $(SRC)/runtime/lte_view_model.c \
		$(SRC)/tech/lte_mib.c $(SRC)/tech/lte_sib1_session.c \
		$(LTE_SI_SRC) $(LTE_SIB1_SRC) -lm
	$(Q)./$(BUILD)/lte_view_model_test

#: [Checks] the 5G screen's scan, cells and operators
check-nr-view-model: $(TESTS)/nr_view_model_test.c $(TESTS)/check.h \
		$(SRC)/runtime/nr_view_model.c $(SRC)/model/nr_view_model.h \
		$(SRC)/model/si_list.h $(SRC)/tech/si_schedule.c $(NR_SIB1_HDR)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/nr_view_model_test \
		$(TESTS)/nr_view_model_test.c $(SRC)/runtime/nr_view_model.c \
		$(SRC)/tech/si_schedule.c -lm
	$(Q)./$(BUILD)/nr_view_model_test

#: [Checks] the SRD screen's tuning, counters and frame log, without a screen
check-srd-view-model: $(TESTS)/srd_view_model_test.c $(TESTS)/check.h \
		$(SRC)/runtime/srd_view_model.c $(SRC)/model/srd_view_model.h \
		$(SRC)/tech/srd_frame.c $(SRC)/tech/srd_dsp.c \
		$(SRC)/core/sdr_dsp.c $(SRC)/core/signal_probe.c \
		$(SRC)/runtime/app.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) \
		-o $(BUILD)/srd_view_model_test \
		$(TESTS)/srd_view_model_test.c $(SRC)/runtime/srd_view_model.c \
		$(SRC)/tech/srd_frame.c $(SRC)/tech/srd_dsp.c \
		$(SRC)/core/sdr_dsp.c $(SRC)/core/signal_probe.c -lm
	$(Q)./$(BUILD)/srd_view_model_test

#: [Checks] the TETRA screen's identity, funnel and log, without a screen
check-tetra-view-model: $(TESTS)/tetra_view_model_test.c $(TESTS)/check.h \
		$(SRC)/runtime/tetra_view_model.c $(SRC)/model/tetra_view_model.h \
		$(SRC)/runtime/app.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) \
		-o $(BUILD)/tetra_view_model_test \
		$(TESTS)/tetra_view_model_test.c $(SRC)/runtime/tetra_view_model.c -lm
	$(Q)./$(BUILD)/tetra_view_model_test

#: [Checks] the ADS-B screen's log and funnel, decided without a screen
check-adsb-view-model: $(TESTS)/adsb_view_model_test.c $(TESTS)/check.h \
		$(SRC)/runtime/adsb_view_model.c $(SRC)/model/adsb_view_model.h \
		$(SRC)/runtime/app.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) \
		-o $(BUILD)/adsb_view_model_test \
		$(TESTS)/adsb_view_model_test.c $(SRC)/runtime/adsb_view_model.c -lm
	$(Q)./$(BUILD)/adsb_view_model_test

#: [Checks] the GSM screen's readouts, decided without a screen
check-gsm-view-model: $(TESTS)/gsm_view_model_test.c $(TESTS)/check.h \
		$(SRC)/runtime/gsm_view_model.c $(SRC)/model/gsm_view_model.h \
		$(SRC)/tech/gsm_bcch.c $(SRC)/tech/gsm_bcch.h \
		$(SRC)/runtime/app.h $(SRC)/tech/scan_plan.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) \
		-o $(BUILD)/gsm_view_model_test \
		$(TESTS)/gsm_view_model_test.c $(SRC)/runtime/gsm_view_model.c \
		$(SRC)/tech/gsm_bcch.c -lm
	$(Q)./$(BUILD)/gsm_view_model_test

check-fm-view-model: $(TESTS)/fm_view_model_test.c $(TESTS)/check.h \
		$(SRC)/runtime/fm_view_model.c $(SRC)/model/fm_view_model.h $(SRC)/runtime/app.h \
		$(SRC)/tech/fm_dsp.c $(SRC)/tech/fm_dsp.h $(SRC)/tech/rds.c $(SRC)/tech/rds.h \
		$(SRC)/core/sdr_dsp.c
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) \
		-o $(BUILD)/fm_view_model_test \
		$(TESTS)/fm_view_model_test.c $(SRC)/runtime/fm_view_model.c \
		$(SRC)/tech/fm_dsp.c $(SRC)/tech/rds.c $(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/fm_view_model_test

# The browser page's own layout, in a real browser (ticket 11). A Node DOM
# shim can assert what the page *decided* and is structurally blind to
# layout -- scrolling, stacking and overlap are properties of a layout
# engine and a shim has none -- so this drives headless Chromium over the
# DevTools protocol and asks the page about itself. No npm: Node's own
# fetch and WebSocket are all CDP needs.
#
# A missing node or chromium is a SKIP that says so, never a silent pass:
# tests/pipelines.sh guards its captures the same way, and CLAUDE.md's
# reason is that a check quietly not running is worse than no check.
#: [Checks] the browser page's layout, in a real browser (WEB_SIZES=; needs node + chromium)
check-web-layout: sdrprobe scripts/web_layout.mjs scripts/gps_planted.mjs scripts/wifi_planted.mjs \
		scripts/viewer_browser.mjs $(WEB_SRC)
	@if ! command -v node >/dev/null 2>&1; then \
		printf '  %-56s %s\n' "the browser page in a real browser" \
			"SKIPPED: no node"; exit 0; fi; \
	if ! command -v chromium >/dev/null 2>&1; then \
		printf '  %-56s %s\n' "the browser page in a real browser" \
			"SKIPPED: no chromium"; exit 0; fi; \
	CHECK_TALLY=$(CHECK_TALLY) node scripts/web_layout.mjs --sizes $(WEB_SIZES)

check-websocket: $(TESTS)/websocket_test.c $(TESTS)/check.h \
		$(SRC)/server/websocket.c $(SRC)/server/websocket.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) \
		-o $(BUILD)/websocket_test \
		$(TESTS)/websocket_test.c $(SRC)/server/websocket.c -lm
	$(Q)./$(BUILD)/websocket_test

check-json-writer: $(TESTS)/json_writer_test.c $(TESTS)/check.h \
		$(SRC)/server/json_writer.c $(SRC)/server/json_writer.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) -o $(BUILD)/json_writer_test \
		$(TESTS)/json_writer_test.c $(SRC)/server/json_writer.c -lm
	$(Q)./$(BUILD)/json_writer_test

check-viewer-message: $(TESTS)/viewer_message_test.c $(TESTS)/check.h \
		$(SRC)/server/viewer_message.c $(SRC)/server/viewer_message.h \
		$(SRC)/server/json_writer.c $(SRC)/server/json_writer.h \
		$(SRC)/server/viewer_stream.h $(SRC)/server/wire_bytes.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) \
		-o $(BUILD)/viewer_message_test $(TESTS)/viewer_message_test.c \
		$(SRC)/server/viewer_message.c $(SRC)/server/json_writer.c \
		$(SRC)/tech/wifi_frame.c -lm
	$(Q)./$(BUILD)/viewer_message_test

# The Viewer link over real loopback sockets -- no receiver, no hardware.
check-viewer-link: $(TESTS)/viewer_link_test.c $(TESTS)/check.h \
		$(SRC)/server/viewer_link.c $(SRC)/server/viewer_link.h \
		$(SRC)/server/viewer_message.c $(SRC)/server/viewer_message.h \
		$(SRC)/server/json_writer.c $(SRC)/server/json_writer.h \
		$(SRC)/server/viewer_stream.h $(SRC)/server/wire_bytes.h $(BUILD)/viewer_page.h \
		$(SRC)/server/websocket.c $(SRC)/server/websocket.h \
		$(SRC)/runtime/scope_view_model.c $(SRC)/model/scope_view_model.h \
		$(SRC)/runtime/receiver_view_model.c $(SRC)/model/receiver_view_model.h \
		$(SRC)/model/survey_view_model.h $(SRC)/model/fm_view_model.h $(SRC)/model/survey_mark.h \
		$(SRC)/runtime/debug_log.c $(SRC)/runtime/debug_log.h \
		$(SRC)/server/viewer_command.c $(SRC)/server/viewer_command.h $(SRC)/runtime/screen.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) $(WEB_CFLAGS) \
		-o $(BUILD)/viewer_link_test \
		$(TESTS)/viewer_link_test.c $(SRC)/server/viewer_link.c \
		$(SRC)/server/viewer_message.c $(SRC)/server/json_writer.c \
		$(SRC)/server/websocket.c $(SRC)/runtime/scope_view_model.c $(SRC)/runtime/receiver_view_model.c \
		$(SRC)/runtime/debug_log.c $(SRC)/server/viewer_command.c -lm
	$(Q)./$(BUILD)/viewer_link_test

# The percentage arithmetic behind the Health panel's server-CPU reading,
# against synthetic (wall, cpu) samples -- no process, no socket.
check-process-cpu: $(TESTS)/process_cpu_test.c $(TESTS)/check.h \
		$(SRC)/server/process_cpu.c $(SRC)/server/process_cpu.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) -o $(BUILD)/process_cpu_test \
		$(TESTS)/process_cpu_test.c $(SRC)/server/process_cpu.c -lm
	$(Q)./$(BUILD)/process_cpu_test

# The Viewer command line parser (ticket 06), alone: no socket, no
# struct app, no receiver -- what it accepts and, deliberately more of
# what it rejects.
check-viewer-command: $(TESTS)/viewer_command_test.c $(TESTS)/check.h \
		$(SRC)/server/viewer_command.c $(SRC)/server/viewer_command.h $(SRC)/runtime/screen.h \
		$(SRC)/core/ppm.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) -o $(BUILD)/viewer_command_test \
		$(TESTS)/viewer_command_test.c $(SRC)/server/viewer_command.c -lm
	$(Q)./$(BUILD)/viewer_command_test

check-signal-frame: $(TESTS)/signal_frame_test.c $(TESTS)/check.h \
		$(SRC)/core/signal_frame.c $(SRC)/core/signal_frame.h \
		$(SRC)/core/sdr_dsp.c $(SRC)/core/sdr_dsp.h $(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/signal_frame_test \
		$(TESTS)/signal_frame_test.c $(SRC)/core/signal_frame.c \
		$(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/signal_frame_test

check-sdr-dsp: $(TESTS)/sdr_dsp_test.c $(TESTS)/check.h $(SRC)/core/sdr_dsp.c $(SRC)/core/sdr_dsp.h \
		$(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/sdr_dsp_test \
		$(TESTS)/sdr_dsp_test.c $(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/sdr_dsp_test

check-gsm-dsp: $(TESTS)/gsm_dsp_test.c $(TESTS)/check.h $(SRC)/tech/gsm_dsp.c $(SRC)/tech/gsm_dsp.h \
		$(SRC)/core/sdr_dsp.c $(SRC)/core/sdr_dsp.h \
		$(SRC)/core/capture_sidecar.h $(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/gsm_dsp_test \
		$(TESTS)/gsm_dsp_test.c $(SRC)/tech/gsm_dsp.c $(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/gsm_dsp_test

# The band plan is a table, not DSP: its own check, and the only one here that
# links nothing at all.
# FM broadcast: the discriminator and the 19 kHz pilot every other rate in the
# multiplex is derived from. Probe side, links libm only.
# RDS: the block code, the search that finds group boundaries without a
# preamble, and what a station says about itself. Decoder side; links fm_dsp
# only to reach the real capture.
check-rds: $(TESTS)/rds_test.c $(TESTS)/check.h $(SRC)/tech/rds.c $(SRC)/tech/rds.h \
		$(SRC)/tech/fm_dsp.c $(SRC)/tech/fm_dsp.h \
		$(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/rds_test \
		$(TESTS)/rds_test.c $(SRC)/tech/rds.c $(SRC)/tech/fm_dsp.c -lm
	$(Q)./$(BUILD)/rds_test

# Band II's scan: the 100 kHz raster, that the coarse sweep covers the band
# with no gap, and what the two passes cost.
check-fm-scan: $(TESTS)/fm_scan_test.c $(TESTS)/check.h $(SRC)/tech/fm_scan.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/fm_scan_test \
		$(TESTS)/fm_scan_test.c -lm
	$(Q)./$(BUILD)/fm_scan_test

# And its sequence, pass by pass, over the same rules.
check-fm-scan-session: $(TESTS)/fm_scan_session_test.c $(TESTS)/check.h \
		$(SRC)/tech/fm_scan_session.c $(SRC)/tech/fm_scan_session.h \
		$(SRC)/tech/fm_scan.h $(SRC)/core/sdr_dsp.c $(SRC)/core/sdr_dsp.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/fm_scan_session_test \
		$(TESTS)/fm_scan_session_test.c $(SRC)/tech/fm_scan_session.c \
		$(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/fm_scan_session_test

check-fm-dsp: $(TESTS)/fm_dsp_test.c $(TESTS)/check.h $(SRC)/tech/fm_dsp.c \
		$(SRC)/tech/fm_dsp.h \
		$(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/fm_dsp_test \
		$(TESTS)/fm_dsp_test.c $(SRC)/tech/fm_dsp.c -lm
	$(Q)./$(BUILD)/fm_dsp_test

# Which allocations the survey offers to sweep, what range each means, and
# the dwell that comes with it. Reads the band plan, links no receiver.
check-survey-bands: $(TESTS)/survey_bands_test.c $(TESTS)/check.h \
		$(SRC)/core/survey_bands.h $(SRC)/core/band_plan.c $(SRC)/core/band_plan.h \
		$(SRC)/core/survey_sweep.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/survey_bands_test \
		$(TESTS)/survey_bands_test.c $(SRC)/core/band_plan.c -lm
	$(Q)./$(BUILD)/survey_bands_test

check-band-plan: $(TESTS)/band_plan_test.c $(TESTS)/check.h $(SRC)/core/band_plan.c $(SRC)/core/band_plan.h $(SRC)/model/band_plan_view.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/band_plan_test \
		$(TESTS)/band_plan_test.c $(SRC)/core/band_plan.c -lm
	$(Q)./$(BUILD)/band_plan_test

check-adsb-dsp: $(TESTS)/adsb_dsp_test.c $(TESTS)/check.h $(SRC)/tech/adsb_dsp.c $(SRC)/tech/adsb_dsp.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/adsb_dsp_test \
		$(TESTS)/adsb_dsp_test.c $(SRC)/tech/adsb_dsp.c -lm
	$(Q)./$(BUILD)/adsb_dsp_test

# The LTE cell search: the channel map, the three sequences the standard
# fixes, and a whole frame synthesised here and read back. The frame is what
# makes it worth running -- every mapping the plugin uses is written out a
# second time and independently, so agreement means something.
check-lte-dsp: $(TESTS)/lte_dsp_test.c $(TESTS)/check.h $(SRC)/tech/lte_dsp.c \
		$(SRC)/tech/lte_dsp.h $(SRC)/tech/lte_gold.h $(SRC)/tech/lte_convolutional.h $(SRC)/tech/lte_mib.c $(SRC)/tech/lte_mib.h \
		$(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/lte_dsp_test \
		$(TESTS)/lte_dsp_test.c $(SRC)/tech/lte_dsp.c $(SRC)/tech/lte_mib.c -lm
	$(Q)./$(BUILD)/lte_dsp_test

# And the Decoder side of LTE: 480 soft bits to a Master Information Block.
# Scrambling, rate matching, a tail-biting trellis and a masked parity, each
# pushed on in both directions. No samples, no receiver.
check-lte-mib: $(TESTS)/lte_mib_test.c $(TESTS)/check.h $(SRC)/tech/lte_mib.c \
		$(SRC)/tech/lte_mib.h $(SRC)/tech/lte_gold.h $(SRC)/tech/lte_convolutional.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/lte_mib_test \
		$(TESTS)/lte_mib_test.c $(SRC)/tech/lte_mib.c -lm
	$(Q)./$(BUILD)/lte_mib_test

# The LTE band scan's order: every channel of a band named exactly once, and
# the likely carrier centres named first. Links lte_dsp.c for the band table.
check-lte-scan: $(TESTS)/lte_scan_test.c $(TESTS)/check.h $(SRC)/tech/lte_scan.h \
		$(SRC)/tech/lte_remove.h $(SRC)/tech/lte_sib1_session.h \
		$(SRC)/tech/lte_dsp.c $(SRC)/tech/lte_dsp.h \
		$(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/lte_scan_test \
		$(TESTS)/lte_scan_test.c $(SRC)/tech/lte_dsp.c -lm
	$(Q)./$(BUILD)/lte_scan_test

# And its sequence, pass by pass, over the same rules.
check-lte-scan-session: $(TESTS)/lte_scan_session_test.c $(TESTS)/check.h \
		$(TESTS)/lte_si_stub.h $(SRC)/tech/lte_scan_session.c \
		$(SRC)/tech/lte_sib1_session.c $(SRC)/tech/si_schedule.c $(DSP_HDR)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/lte_scan_session_test \
		$(TESTS)/lte_scan_session_test.c $(SRC)/tech/lte_scan_session.c \
		$(SRC)/tech/lte_sib1_session.c $(SRC)/tech/si_schedule.c -lm
	$(Q)./$(BUILD)/lte_scan_session_test

check-wifi-ofdm: $(TESTS)/wifi_ofdm_test.c $(TESTS)/check.h \
		$(TESTS)/wifi_annex.h $(TESTS)/wifi_tx.h $(SRC)/tech/wifi_ofdm.c \
		$(SRC)/tech/wifi_ofdm.h $(SRC)/tech/wifi_phy.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/wifi_ofdm_test \
		$(TESTS)/wifi_ofdm_test.c $(SRC)/tech/wifi_ofdm.c -lm
	$(Q)./$(BUILD)/wifi_ofdm_test

check-wifi-dsss: $(TESTS)/wifi_dsss_test.c $(TESTS)/check.h \
		$(TESTS)/wifi_b_tx.h $(TESTS)/wifi_tx.h $(SRC)/tech/wifi_dsss.c \
		$(SRC)/tech/wifi_dsss.h $(SRC)/tech/wifi_phy.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/wifi_dsss_test \
		$(TESTS)/wifi_dsss_test.c $(SRC)/tech/wifi_dsss.c -lm
	$(Q)./$(BUILD)/wifi_dsss_test

check-wifi-frame: $(TESTS)/wifi_frame_test.c $(TESTS)/check.h \
		$(TESTS)/wifi_annex.h $(TESTS)/wifi_frames.h \
		$(SRC)/tech/wifi_frame.c $(SRC)/tech/wifi_frame.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/wifi_frame_test \
		$(TESTS)/wifi_frame_test.c $(SRC)/tech/wifi_frame.c -lm
	$(Q)./$(BUILD)/wifi_frame_test

check-wifi-stream: $(TESTS)/wifi_stream_test.c $(TESTS)/check.h \
		$(TESTS)/wifi_b_tx.h $(TESTS)/wifi_tx.h $(TESTS)/wifi_frames.h \
		$(WIFI_SRC) $(WIFI_HDR)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/wifi_stream_test \
		$(TESTS)/wifi_stream_test.c $(WIFI_SRC) -lm
	$(Q)./$(BUILD)/wifi_stream_test

check-wifi-session: $(TESTS)/wifi_session_test.c $(TESTS)/check.h \
		$(TESTS)/wifi_tx.h $(TESTS)/wifi_frames.h $(WIFI_SRC) $(WIFI_HDR)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/wifi_session_test \
		$(TESTS)/wifi_session_test.c $(WIFI_SRC) -lm
	$(Q)./$(BUILD)/wifi_session_test

check-wifi-listen: $(TESTS)/wifi_listen_test.c $(TESTS)/check.h \
		$(TESTS)/wifi_tx.h $(TESTS)/wifi_frames.h $(WIFI_SRC) $(WIFI_HDR) \
		$(SRC)/runtime/wifi_listen.c $(SRC)/runtime/wifi_listen.h \
		$(SRC)/runtime/acquisition.h $(SRC)/core/iq_ring.c \
		$(SRC)/core/iq_ring.h $(SRC)/core/sdr_dsp.c $(SRC)/core/sdr_dsp.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -pthread -o $(BUILD)/wifi_listen_test \
		$(TESTS)/wifi_listen_test.c $(SRC)/runtime/wifi_listen.c \
		$(WIFI_SRC) $(SRC)/core/iq_ring.c $(SRC)/core/sdr_dsp.c -lm -pthread
	$(Q)./$(BUILD)/wifi_listen_test

check-wifi-scan-session: $(TESTS)/wifi_scan_session_test.c $(TESTS)/check.h \
		$(SRC)/tech/wifi_scan_session.c $(SRC)/tech/wifi_scan_session.h \
		$(SRC)/tech/wifi_channel.h $(SRC)/tech/wifi_phy.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/wifi_scan_session_test \
		$(TESTS)/wifi_scan_session_test.c $(SRC)/tech/wifi_scan_session.c -lm
	$(Q)./$(BUILD)/wifi_scan_session_test

WIFI_AIR=$(TESTS)/check.h $(TESTS)/wifi_air.h $(TESTS)/wifi_tx.h \
	$(TESTS)/wifi_frames.h $(WIFI_SRC) $(WIFI_HDR)

check-wifi-pcap: $(TESTS)/wifi_pcap_test.c $(WIFI_AIR)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/wifi_pcap_test \
		$(TESTS)/wifi_pcap_test.c $(WIFI_SRC) -lm
	$(Q)./$(BUILD)/wifi_pcap_test

check-wifi-view-model: $(TESTS)/wifi_view_model_test.c $(WIFI_AIR) \
		$(SRC)/runtime/wifi_view_model.c $(SRC)/model/wifi_view_model.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/wifi_view_model_test \
		$(TESTS)/wifi_view_model_test.c $(SRC)/runtime/wifi_view_model.c \
		$(WIFI_SRC) -lm
	$(Q)./$(BUILD)/wifi_view_model_test

check-wifi-view: $(TESTS)/wifi_view_test.c $(TESTS)/check.h \
		$(TESTS)/wifi_tx.h $(TESTS)/wifi_frames.h $(SRC)/runtime/wifi_runtime.c \
		$(SRC)/runtime/wifi_listen.c $(SRC)/runtime/receiver_borrow.c \
		$(SRC)/core/iq_ring.c $(SRC)/core/sdr_dsp.c $(WIFI_SRC) $(CORE_HDR) $(DSP_HDR)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -pthread -o $(BUILD)/wifi_view_test \
		$(TESTS)/wifi_view_test.c $(SRC)/runtime/wifi_runtime.c \
		$(SRC)/runtime/wifi_listen.c $(SRC)/runtime/receiver_borrow.c \
		$(WIFI_SRC) $(SRC)/core/iq_ring.c $(SRC)/core/sdr_dsp.c -lm -pthread
	$(Q)./$(BUILD)/wifi_view_test

check-nr-dsp: $(TESTS)/nr_dsp_test.c $(TESTS)/check.h $(SRC)/tech/nr_dsp.c \
		$(SRC)/tech/nr_dsp.h $(SRC)/tech/nr_mib.c $(SRC)/tech/nr_mib.h $(SRC)/tech/nr_polar.c $(SRC)/tech/nr_polar.h \
		$(SRC)/tech/lte_gold.h $(SRC)/tech/lte_dsp.c $(SRC)/tech/lte_dsp.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/nr_dsp_test \
		$(TESTS)/nr_dsp_test.c $(SRC)/tech/nr_dsp.c $(SRC)/tech/nr_mib.c \
		$(SRC)/tech/nr_polar.c $(SRC)/tech/lte_dsp.c -lm
	$(Q)./$(BUILD)/nr_dsp_test

check-nr-mib: $(TESTS)/nr_mib_test.c $(TESTS)/check.h $(SRC)/tech/nr_mib.c \
		$(SRC)/tech/nr_mib.h $(SRC)/tech/nr_polar.c $(SRC)/tech/nr_polar.h \
		$(SRC)/tech/lte_gold.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/nr_mib_test \
		$(TESTS)/nr_mib_test.c $(SRC)/tech/nr_mib.c $(SRC)/tech/nr_polar.c -lm
	$(Q)./$(BUILD)/nr_mib_test

check-nr-control: $(TESTS)/nr_control_test.c $(TESTS)/check.h \
		$(SRC)/tech/nr_control.c $(SRC)/tech/nr_control.h \
		$(SRC)/tech/nr_polar.c $(SRC)/tech/nr_polar.h $(SRC)/tech/lte_gold.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/nr_control_test \
		$(TESTS)/nr_control_test.c $(SRC)/tech/nr_control.c \
		$(SRC)/tech/nr_polar.c -lm
	$(Q)./$(BUILD)/nr_control_test

check-nr-shared: $(TESTS)/nr_shared_test.c $(TESTS)/check.h \
		$(SRC)/tech/nr_shared.c $(SRC)/tech/nr_shared.h \
		$(SRC)/tech/nr_ldpc.c $(SRC)/tech/nr_ldpc.h \
		$(SRC)/tech/nr_control.h $(SRC)/tech/lte_gold.h \
		$(SRC)/tech/lte_convolutional.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/nr_shared_test \
		$(TESTS)/nr_shared_test.c $(SRC)/tech/nr_shared.c \
		$(SRC)/tech/nr_ldpc.c -lm
	$(Q)./$(BUILD)/nr_shared_test

check-nr-sib1-message: $(TESTS)/nr_sib1_message_test.c $(TESTS)/check.h \
		$(SRC)/tech/nr_sib1_message.c $(SRC)/tech/nr_sib1_message.h \
		$(SRC)/tech/packed_bits.h $(SRC)/tech/si_schedule.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/nr_sib1_message_test \
		$(TESTS)/nr_sib1_message_test.c $(SRC)/tech/nr_sib1_message.c
	$(Q)./$(BUILD)/nr_sib1_message_test

NR_SIB1_SRC=$(SRC)/tech/nr_sib1.c $(SRC)/tech/nr_control.c \
	$(SRC)/tech/nr_shared.c $(SRC)/tech/nr_ldpc.c $(SRC)/tech/nr_sib1_message.c \
	$(SRC)/tech/nr_dsp.c $(SRC)/tech/nr_mib.c $(SRC)/tech/nr_polar.c \
	$(SRC)/tech/lte_dsp.c $(SRC)/core/sdr_dsp.c
NR_SIB1_HDR=$(SRC)/tech/nr_sib1.h $(SRC)/tech/nr_control.h \
	$(SRC)/tech/nr_shared.h $(SRC)/tech/nr_ldpc.h $(SRC)/tech/nr_sib1_message.h \
	$(SRC)/tech/packed_bits.h $(SRC)/tech/si_schedule.h $(SRC)/tech/lte_convolutional.h \
	$(SRC)/tech/nr_dsp.h $(SRC)/tech/nr_mib.h $(SRC)/tech/nr_polar.h \
	$(SRC)/tech/nr_scan.h $(SRC)/tech/lte_dsp.h $(SRC)/tech/lte_gold.h \
	$(SRC)/core/sdr_dsp.h

check-nr-sib1: $(TESTS)/nr_sib1_test.c $(TESTS)/check.h $(NR_SIB1_SRC) \
		$(NR_SIB1_HDR) $(SRC)/core/capture_sidecar.h \
		$(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/nr_sib1_test \
		$(TESTS)/nr_sib1_test.c $(NR_SIB1_SRC) -lm
	$(Q)./$(BUILD)/nr_sib1_test

check-nr-whose: $(TESTS)/nr_whose_test.c $(TESTS)/check.h \
		$(SRC)/tech/nr_whose.c $(SRC)/tech/nr_whose.h $(NR_SIB1_SRC) \
		$(NR_SIB1_HDR) $(SRC)/core/capture_sidecar.h \
		$(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/nr_whose_test \
		$(TESTS)/nr_whose_test.c $(SRC)/tech/nr_whose.c $(NR_SIB1_SRC) -lm
	$(Q)./$(BUILD)/nr_whose_test

check-nr-view: $(TESTS)/nr_view_test.c $(TESTS)/check.h \
		$(SRC)/runtime/nr_runtime.c $(SRC)/runtime/receiver_borrow.c \
		$(SRC)/tech/nr_whose.c $(SRC)/tech/nr_scan_session.c $(SRC)/core/iq_ring.c $(SRC)/core/sdr_dsp.c $(CORE_HDR) $(DSP_HDR)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/nr_view_test \
		$(TESTS)/nr_view_test.c $(SRC)/runtime/nr_runtime.c \
		$(SRC)/runtime/receiver_borrow.c $(SRC)/tech/nr_whose.c $(SRC)/tech/nr_scan_session.c \
		$(SRC)/core/iq_ring.c $(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/nr_view_test

check-nr-scan-session: $(TESTS)/nr_scan_session_test.c $(TESTS)/check.h \
		$(SRC)/tech/nr_scan_session.c $(SRC)/tech/nr_scan_session.h \
		$(SRC)/tech/nr_whose.h $(NR_SIB1_HDR)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/nr_scan_session_test \
		$(TESTS)/nr_scan_session_test.c $(SRC)/tech/nr_scan_session.c -lm
	$(Q)./$(BUILD)/nr_scan_session_test

check-nr-scan: $(TESTS)/nr_scan_test.c $(TESTS)/check.h $(NR_SIB1_HDR)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/nr_scan_test \
		$(TESTS)/nr_scan_test.c -lm
	$(Q)./$(BUILD)/nr_scan_test

# Command-line parsing: every flag, every rejection. Pure text in, options
# out, so it links nothing at all.
# The antenna and site that persist between runs. Mostly text in, text out --
# and one test that writes files, because ADR-0022's amended promise is that a
# legacy site-only history is never opened, which nothing pure can assert. It
# runs in a temporary directory of its own and never touches surveys/.
check-installation: $(TESTS)/installation_test.c $(TESTS)/check.h \
		$(SRC)/runtime/config.h \
		$(SRC)/runtime/installation.h $(SRC)/runtime/installation.c $(SRC)/runtime/config.c \
		$(SRC)/runtime/debug_log.c $(SRC)/runtime/debug_log.h \
		$(SRC)/runtime/site_history.h $(SRC)/runtime/site_history.c
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/installation_test \
		$(TESTS)/installation_test.c $(SRC)/runtime/installation.c \
		$(SRC)/runtime/config.c $(SRC)/runtime/site_history.c $(SRC)/runtime/debug_log.c -lm
	$(Q)./$(BUILD)/installation_test

check-config: $(TESTS)/config_test.c $(TESTS)/check.h $(SRC)/runtime/config.c \
		$(SRC)/runtime/debug_log.c $(SRC)/runtime/debug_log.h \
		$(SRC)/runtime/config.h $(SRC)/core/sdr_dsp.h \
		$(SRC)/core/device_profile.h \
		$(SRC)/core/ppm.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/config_test \
		$(TESTS)/config_test.c $(SRC)/runtime/config.c $(SRC)/runtime/debug_log.c -lm
	$(Q)./$(BUILD)/config_test

# Naming a saved sweep, and escaping what goes in it. The write itself needs a
# receiver and a directory; these two do not, and they are where it goes wrong.
check-survey-record: $(TESTS)/survey_record_test.c $(TESTS)/check.h \
		$(SRC)/runtime/survey_record.c $(SRC)/runtime/survey_record.h \
		$(SRC)/core/survey_carrier.h $(SRC)/core/survey_confirm.h \
		$(SRC)/core/survey_suspect.h $(SRC)/core/reading_origin.h $(SRC)/core/clock_chain.h $(SRC)/core/survey_sweep.h \
		$(SRC)/core/band_plan.c $(SRC)/core/band_plan.h \
		$(SRC)/core/sdr_dsp.c $(SRC)/core/sdr_dsp.h $(SRC)/runtime/installation.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/survey_record_test \
		$(TESTS)/survey_record_test.c $(SRC)/runtime/survey_record.c \
		$(SRC)/core/band_plan.c $(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/survey_record_test

check-survey-store: $(TESTS)/survey_store_test.c $(TESTS)/check.h \
		$(SRC)/runtime/survey_store.c $(SRC)/runtime/survey_store.h \
		$(SRC)/runtime/survey_record.c $(SRC)/runtime/survey_record.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) \
		-o $(BUILD)/survey_store_test $(TESTS)/survey_store_test.c \
		$(SRC)/runtime/survey_store.c $(SRC)/runtime/survey_record.c $(SRC)/core/sdr_dsp.c \
		$(SRC)/core/band_plan.c -lm
	$(Q)./$(BUILD)/survey_store_test

# One LTE chain walk, over both external captures. No window, no receiver.
check-lte-chain-analysis: $(TESTS)/lte_chain_analysis_test.c $(TESTS)/check.h $(TESTS)/lte_blank.h \
		$(SRC)/tech/lte_chain_analysis.c $(SRC)/tech/lte_chain_analysis.h \
		$(SRC)/tech/lte_confirm.h $(SRC)/tech/lte_stats.h $(SRC)/tech/lte_session.c $(SRC)/tech/lte_measure.c $(SRC)/tech/lte_hold.c $(SRC)/tech/lte_remove.c \
		$(SRC)/tech/lte_session.h $(SRC)/tech/lte_measure.h $(SRC)/tech/lte_hold.h $(SRC)/tech/lte_dsp.c $(SRC)/tech/lte_dsp.h \
		$(SRC)/tech/lte_mib.c $(SRC)/tech/lte_mib.h $(SRC)/core/sdr_dsp.c \
		$(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/lte_chain_analysis_test \
		$(TESTS)/lte_chain_analysis_test.c $(SRC)/tech/lte_chain_analysis.c \
		$(SRC)/tech/lte_session.c $(SRC)/tech/lte_measure.c $(SRC)/tech/lte_hold.c $(SRC)/tech/lte_remove.c $(SRC)/tech/lte_dsp.c $(SRC)/tech/lte_mib.c \
		$(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/lte_chain_analysis_test

# A clock family in octaves rather than harmonics: f, 2f, 4f and never 3f.
check-clock-chain: $(TESTS)/clock_chain_test.c $(TESTS)/check.h \
		$(SRC)/core/clock_chain.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/clock_chain_test \
		$(TESTS)/clock_chain_test.c -lm
	$(Q)./$(BUILD)/clock_chain_test

# Whose oscillator a reading belongs to: three numbers, no receiver.
check-reading-origin: $(TESTS)/reading_origin_test.c $(TESTS)/check.h \
		$(SRC)/core/reading_origin.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/reading_origin_test \
		$(TESTS)/reading_origin_test.c -lm
	$(Q)./$(BUILD)/reading_origin_test

# What a site has heard before, and how a sweep is judged against it.
check-site-history: $(TESTS)/site_history_test.c $(TESTS)/check.h \
		$(SRC)/runtime/site_history.c $(SRC)/runtime/site_history.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/site_history_test \
		$(TESTS)/site_history_test.c $(SRC)/runtime/site_history.c -lm
	$(Q)./$(BUILD)/site_history_test

# Asking again about what a sweep called new or missing.
check-survey-confirm: $(TESTS)/survey_confirm_test.c $(TESTS)/check.h \
		$(SRC)/core/survey_confirm.h $(SRC)/core/survey_sweep.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/survey_confirm_test \
		$(TESTS)/survey_confirm_test.c -lm
	$(Q)./$(BUILD)/survey_confirm_test

# Local maxima to signals: one carrier has several, and reporting each is how
# one station becomes five things to remember.
check-survey-carrier: $(TESTS)/survey_carrier_test.c $(TESTS)/check.h \
		$(SRC)/core/survey_carrier.h $(SRC)/core/sdr_dsp.h \
		$(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/survey_carrier_test \
		$(TESTS)/survey_carrier_test.c -lm
	$(Q)./$(BUILD)/survey_carrier_test

check-options: $(TESTS)/options_test.c $(TESTS)/check.h $(SRC)/runtime/options.c $(SRC)/runtime/options.h $(SRC)/runtime/screen.h \
		$(SRC)/core/ppm.h $(NR_SIB1_HDR)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/options_test \
		$(TESTS)/options_test.c $(SRC)/runtime/options.c -lm
	$(Q)./$(BUILD)/options_test

# Whole paths through the built program, over the captures in testfiles/:
# decode, record, and the flags that reach them. Needs the binary and about ten
# seconds; needs no receiver and nobody watching.
#: [Gate] the built program over testfiles/, asserting on stdout
check-pipelines: sdrprobe $(TESTS)/pipelines.sh $(FORMAT16)
	@$(TESTS)/pipelines.sh

# When a frequency correction may be trusted (ADR-0004). Pure arithmetic, so
# the rule can be checked clause by clause without a receiver.
check-calibration: $(TESTS)/calibration_gate_test.c $(TESTS)/check.h $(SRC)/runtime/calibration_gate.h \
		$(SRC)/core/ppm.h $(SRC)/runtime/gps_reference.h $(SRC)/runtime/device_backend.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/calibration_gate_test \
		$(TESTS)/calibration_gate_test.c -lm
	$(Q)./$(BUILD)/calibration_gate_test

#: [Checks] calibrating on the GPS's pulse, and losing the fix or the pulse
check-gps-calibration: $(TESTS)/gps_calibration_test.c $(TESTS)/check.h \
		$(TESTS)/fake_backend.c $(TESTS)/fake_backend.h \
		$(SRC)/runtime/gps_calibration.c $(SRC)/runtime/calibration_apply.c \
		$(SRC)/runtime/installation.c $(SRC)/runtime/config.c \
		$(SRC)/runtime/site_history.c $(SRC)/runtime/options.c \
		$(SRC)/runtime/debug_log.c $(CORE_HDR) $(DSP_HDR)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -I$(TESTS) \
		-o $(BUILD)/gps_calibration_test \
		$(TESTS)/gps_calibration_test.c $(TESTS)/fake_backend.c \
		$(SRC)/runtime/gps_calibration.c $(SRC)/runtime/calibration_apply.c \
		$(SRC)/runtime/installation.c $(SRC)/runtime/config.c \
		$(SRC)/runtime/site_history.c $(SRC)/runtime/options.c \
		$(SRC)/runtime/debug_log.c -lm
	$(Q)./$(BUILD)/gps_calibration_test

# The debug log: off unless asked for, and one flushed line per event.
check-debug-log: $(TESTS)/debug_log_test.c $(TESTS)/check.h \
		$(SRC)/runtime/debug_log.c $(SRC)/runtime/debug_log.h $(SRC)/runtime/screen.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/debug_log_test \
		$(TESTS)/debug_log_test.c $(SRC)/runtime/debug_log.c -lm
	$(Q)./$(BUILD)/debug_log_test

# The BCCH: four bursts to a System Information message. The Decoder context's
# side of GSM -- interleaving, the Fire code, the convolutional code, and what
# the message says. No samples, no receiver.
check-gsm-bcch: $(TESTS)/gsm_bcch_test.c $(TESTS)/check.h $(SRC)/tech/gsm_bcch.c \
		$(SRC)/tech/gsm_bcch.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/gsm_bcch_test \
		$(TESTS)/gsm_bcch_test.c $(SRC)/tech/gsm_bcch.c -lm
	$(Q)./$(BUILD)/gsm_bcch_test

# Whether consecutive SCH decodes hang together: the hyperframe wrap, the
# elapsed time a frame number is judged against, and a BSIC that changes.
check-fm-session: $(TESTS)/fm_session_test.c $(TESTS)/check.h \
		$(SRC)/tech/fm_session.c $(SRC)/tech/fm_session.h $(SRC)/tech/fm_dsp.c \
		$(SRC)/tech/rds.c $(SRC)/tech/fm_scan.h $(SRC)/core/sdr_dsp.c \
		$(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/fm_session_test \
		$(TESTS)/fm_session_test.c $(SRC)/tech/fm_session.c $(SRC)/tech/fm_dsp.c \
		$(SRC)/tech/rds.c $(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/fm_session_test

check-adsb-session: $(TESTS)/adsb_session_test.c $(TESTS)/check.h \
		$(SRC)/tech/adsb_session.c $(SRC)/tech/adsb_session.h $(SRC)/tech/adsb_dsp.c \
		$(SRC)/tech/adsb_analysis.h $(SRC)/core/sdr_dsp.c $(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/adsb_session_test \
		$(TESTS)/adsb_session_test.c $(SRC)/tech/adsb_session.c \
		$(SRC)/tech/adsb_dsp.c $(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/adsb_session_test

check-lte-session: $(TESTS)/lte_session_test.c $(TESTS)/check.h $(TESTS)/lte_blank.h \
		$(SRC)/tech/lte_session.c $(SRC)/tech/lte_measure.c $(SRC)/tech/lte_hold.c $(SRC)/tech/lte_remove.c $(SRC)/tech/lte_session.h $(SRC)/tech/lte_measure.h $(SRC)/tech/lte_hold.h $(SRC)/tech/lte_dsp.c \
		$(SRC)/tech/lte_mib.c $(SRC)/tech/lte_stats.h $(SRC)/core/sdr_dsp.c \
		$(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/lte_session_test \
		$(TESTS)/lte_session_test.c $(SRC)/tech/lte_session.c $(SRC)/tech/lte_measure.c $(SRC)/tech/lte_hold.c $(SRC)/tech/lte_remove.c $(SRC)/tech/lte_dsp.c \
		$(SRC)/tech/lte_mib.c $(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/lte_session_test

check-tetra-session: $(TESTS)/tetra_session_test.c $(TESTS)/check.h \
		$(SRC)/tech/tetra_session.c $(SRC)/tech/tetra_session.h $(SRC)/tech/tetra_dsp.c \
		$(SRC)/tech/tetra_sync.c $(SRC)/core/sdr_dsp.c $(SRC)/core/signal_probe.c \
		$(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/tetra_session_test \
		$(TESTS)/tetra_session_test.c $(SRC)/tech/tetra_session.c \
		$(SRC)/tech/tetra_dsp.c $(SRC)/tech/tetra_sync.c $(SRC)/core/sdr_dsp.c \
		$(SRC)/core/signal_probe.c -lm
	$(Q)./$(BUILD)/tetra_session_test

check-gsm-session: $(TESTS)/gsm_session_test.c $(TESTS)/check.h \
		$(SRC)/tech/gsm_session.c $(SRC)/tech/gsm_session.h $(SRC)/tech/gsm_dsp.c \
		$(SRC)/tech/gsm_bcch.c $(SRC)/core/sdr_dsp.c $(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/gsm_session_test \
		$(TESTS)/gsm_session_test.c $(SRC)/tech/gsm_session.c \
		$(SRC)/tech/gsm_dsp.c $(SRC)/tech/gsm_bcch.c $(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/gsm_session_test

check-gsm-continuity: $(TESTS)/gsm_continuity_test.c $(TESTS)/check.h \
		$(SRC)/tech/gsm_continuity.h $(SRC)/runtime/screen.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/gsm_continuity_test \
		$(TESTS)/gsm_continuity_test.c -lm
	$(Q)./$(BUILD)/gsm_continuity_test

# What the ADS-B view decides: whether Mode S could be there, which frame the
# analysis charts describe, the message log, and the funnel counters.
check-adsb-analysis: $(TESTS)/adsb_analysis_test.c $(TESTS)/check.h \
		$(SRC)/tech/adsb_analysis.h $(SRC)/tech/gsm_continuity.h $(SRC)/runtime/screen.h $(SRC)/tech/adsb_dsp.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/adsb_analysis_test \
		$(TESTS)/adsb_analysis_test.c -lm
	$(Q)./$(BUILD)/adsb_analysis_test

# The GSM 900 band scan: how the downlink is covered, and which channel the
# operator is handed at the end. That single ARFCN is the scan's whole output.
check-scan: $(TESTS)/scan_plan_test.c $(TESTS)/check.h $(SRC)/tech/scan_plan.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/scan_plan_test \
		$(TESTS)/scan_plan_test.c -lm
	$(Q)./$(BUILD)/scan_plan_test

# The handoff between the acquisition thread and the renderer: the
# overwriteable slot (ADR-0002), the lossless mode scripted playback needs, and
# the file worker driven against a real capture. Links librtlsdr for the device
# type only -- it never opens one.
check-acquisition: $(TESTS)/acquisition_test.c $(TESTS)/check.h \
		$(SRC)/runtime/acquisition.c $(SRC)/runtime/acquisition.h \
		$(SRC)/core/iq_ring.c $(SRC)/core/iq_ring.h $(SRC)/core/capture_sidecar.h \
		$(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -pthread -o $(BUILD)/acquisition_test \
		$(TESTS)/acquisition_test.c $(SRC)/runtime/acquisition.c $(SRC)/core/iq_ring.c \
		$(shell pkg-config --libs librtlsdr) -lm -pthread
	$(Q)./$(BUILD)/acquisition_test

check-iq-ring: $(TESTS)/iq_ring_test.c $(TESTS)/check.h \
		$(SRC)/core/iq_ring.c $(SRC)/core/iq_ring.h \
		$(SRC)/core/capture_sidecar.h $(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -pthread -o $(BUILD)/iq_ring_test \
		$(TESTS)/iq_ring_test.c $(SRC)/core/iq_ring.c -lm -pthread
	$(Q)./$(BUILD)/iq_ring_test

# Which candidates the survey should warn about: the receiver's own reference
# comb, and the DC offset at each step centre. The check is built from a real
# sweep taken with the antenna disconnected.
check-signal-findings: $(TESTS)/signal_findings_test.c $(TESTS)/check.h \
		$(SRC)/core/signal_findings.h $(SRC)/core/signal_probe.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/signal_findings_test \
		$(TESTS)/signal_findings_test.c -lm
	$(Q)./$(BUILD)/signal_findings_test

check-signal-analysis: $(TESTS)/signal_analysis_test.c $(TESTS)/check.h \
		$(SRC)/runtime/signal_analysis.c $(SRC)/runtime/signal_analysis.h \
		$(SRC)/core/signal_probe.c $(SRC)/core/signal_probe.h \
		$(SRC)/core/signal_findings.h $(SRC)/tech/srd_dsp.c $(SRC)/tech/srd_dsp.h \
		$(SRC)/core/sdr_dsp.c $(SRC)/core/sdr_dsp.h $(SRC)/core/device_profile.h \
		$(SRC)/core/iq_ring.c $(SRC)/core/iq_ring.h $(SRC)/core/capture_sidecar.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -pthread -o $(BUILD)/signal_analysis_test \
		$(TESTS)/signal_analysis_test.c $(SRC)/runtime/signal_analysis.c \
		$(SRC)/core/signal_probe.c $(SRC)/tech/srd_dsp.c $(SRC)/core/sdr_dsp.c \
		$(SRC)/core/iq_ring.c -lm -pthread
	$(Q)./$(BUILD)/signal_analysis_test

# The 16-bit corpus, and the gate every later device-model ticket is measured
# against. `.scratch/device-model/issues/01-a-format-change-moves-no-answer.md`.
#
# The external testfiles/ corpus is 8-bit and its answers are pinned;
# build/testfiles16/ is the
# same signal in the container a 12-bit device delivers, generated here and
# never committed. The check asserts the two arrive as bit-identical floats,
# which settles it for the whole program: there is exactly one byte-to-float
# seam (sdr_dsp_convert_iq) and everything past it
# takes floats.
FORMAT_CAPTURES=gsm_arfcn_69 gsm_arfcn_113 adsb_cpr_pair lte_b20_pci28 \
	tetra_cc17 fm_rds_tsf
FORMAT16=$(foreach capture,$(FORMAT_CAPTURES), \
	$(if $(and $(wildcard testfiles/$(capture).bin), \
		$(wildcard testfiles/$(capture).json)), \
		$(BUILD)/testfiles16/$(capture).bin))

$(BUILD)/rescale_capture: scripts/rescale_capture.c \
		$(SRC)/core/capture_sidecar.h $(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $@ scripts/rescale_capture.c

$(BUILD)/testfiles16/%.bin: testfiles/%.bin testfiles/%.json \
		$(BUILD)/rescale_capture
	@mkdir -p $(BUILD)/testfiles16
	$(Q)./$(BUILD)/rescale_capture $< $@ >/dev/null

# One capture by hand, for a capture outside the corpus above.
#: [Tools] write an 8-bit capture into the 16-bit container a 12-bit device delivers (FILE_RESCALE= OUT_RESCALE=)
rescale-capture: $(BUILD)/rescale_capture
	$(Q)./$(BUILD)/rescale_capture $(FILE_RESCALE) $(OUT_RESCALE)

$(BUILD)/websocket_echo_server: scripts/websocket_echo_server.c \
		$(SRC)/server/websocket.c $(SRC)/server/websocket.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $@ scripts/websocket_echo_server.c \
		$(SRC)/server/websocket.c

#: [Tools] a throwaway HTTP+WebSocket echo server for the manual browser proof ticket 04 asks for (PORT_WEBSOCKET=8765)
websocket-echo-server: $(BUILD)/websocket_echo_server
	$(Q)./$(BUILD)/websocket_echo_server $(PORT_WEBSOCKET)

# Threading a new parameter through a function with dozens of call sites, which
# this repository keeps needing: a device profile through sdr_dsp's three
# functions across six files, a full scale through LTE's three, a reference
# clock through survey_suspect's five. It was a scratch script three times.
#
#     make add-argument FILE=src/foo.c FUNC=bar INDEX=1 VALUE='&app->source'
#     make add-argument FILE=--self-test
#
# Read the diff afterwards: it is a text tool and rewrites a prototype the same
# way it rewrites a call.
#: [Tools] insert an argument into every call of a function (FILE= FUNC= INDEX= VALUE=; FILE=--self-test)
add-argument:
	$(Q)python3 scripts/add_argument.py $(FILE) $(FUNC) $(INDEX) "$(VALUE)"

#: the refactoring tool above, against its own traps
check-add-argument: scripts/add_argument.py
	$(Q)CHECK_TALLY=$(CHECK_TALLY) python3 scripts/add_argument.py --self-test

# The list `make` prints, against the Makefile it is generated from. What it
# guards is a target added without a `#:` line: nothing breaks, the target is
# still listed, and it silently says nothing about itself.
#: every target is listed, and says what it is
check-make-help: scripts/make_help.py Makefile
	$(Q)CHECK_TALLY=$(CHECK_TALLY) python3 scripts/make_help.py --self-test

check-device-backend: $(TESTS)/device_backend_test.c $(TESTS)/check.h \
		$(SRC)/runtime/device_backend.h $(SRC)/runtime/stream_gate.h \
		$(SRC)/core/device_profile.h \
		$(SRC)/core/capture_sidecar.h $(SRC)/runtime/backend_capture.c $(FORMAT16)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/device_backend_test \
		$(TESTS)/device_backend_test.c $(SRC)/runtime/backend_capture.c -lm
	$(Q)./$(BUILD)/device_backend_test

check-soapy-backend: $(TESTS)/soapy_backend_test.c $(TESTS)/check.h \
		$(SRC)/runtime/device_backend.h $(SRC)/runtime/stream_gate.h \
		$(SRC)/core/device_profile.h $(SRC)/core/nmea.h \
		$(SRC)/runtime/backend_soapy.c
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SOAPY_CFLAGS) $(SRC_INC) \
		-o $(BUILD)/soapy_backend_test $(TESTS)/soapy_backend_test.c \
		$(SRC)/runtime/backend_soapy.c -lm
	$(Q)./$(BUILD)/soapy_backend_test

check-capture-sidecar: $(TESTS)/capture_sidecar_test.c $(TESTS)/check.h \
		$(SRC)/core/capture_sidecar.h $(SRC)/core/device_profile.h $(FORMAT16)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/capture_sidecar_test \
		$(TESTS)/capture_sidecar_test.c -lm
	$(Q)./$(BUILD)/capture_sidecar_test

check-probe-capture: $(TESTS)/probe_capture_test.c $(TESTS)/check.h \
		$(PROBE_HDR) $(SRC)/core/sdr_dsp.c
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -Iscripts -o $(BUILD)/probe_capture_test \
		$(TESTS)/probe_capture_test.c $(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/probe_capture_test

# Nothing else in the gate builds a diagnostic, and twice now several had
# stopped compiling with nobody told. Syntax only: it is the includes and the
# signatures that drift.
PROBE_SOURCES=$(sort $(wildcard scripts/*.c))
#: [Checks] every C file in scripts/ still compiles
check-probe-sources: $(PROBE_SOURCES) $(PROBE_HDR) $(wildcard $(SRC)/*/*.h) \
		$(wildcard $(SRC)/tech/*.c)
	$(Q)for f in $(PROBE_SOURCES); do \
		$(CC) $(CFLAGS) $(SRC_INC) -fsyntax-only $$f || \
			{ echo "  FAIL  $$f does not compile"; exit 1; }; \
	done
	$(Q)printf '  %-56s %5d checks   ok\n' \
		"every C file in scripts/ still compiles" $(words $(PROBE_SOURCES))
	$(Q)if [ -n "$$CHECK_TALLY" ]; then \
		echo "$(words $(PROBE_SOURCES)) 0" >> "$$CHECK_TALLY"; fi

check-device-profile: $(TESTS)/device_profile_test.c $(TESTS)/check.h \
		$(SRC)/core/device_profile.h $(SRC)/core/survey_bands.h \
		$(SRC)/core/survey_sweep.h $(SRC)/core/survey_suspect.h $(SRC)/core/reading_origin.h $(SRC)/core/clock_chain.h $(SRC)/core/band_plan.h \
		$(SRC)/core/sdr_dsp.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/device_profile_test \
		$(TESTS)/device_profile_test.c -lm
	$(Q)./$(BUILD)/device_profile_test

check-sample-format: $(TESTS)/sample_format_test.c scripts/rescale_capture.c $(TESTS)/check.h \
		$(SRC)/core/sdr_dsp.c $(SRC)/core/sdr_dsp.h $(FORMAT16) \
		$(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/sample_format_test \
		$(TESTS)/sample_format_test.c $(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/sample_format_test

check-signal-probe: $(TESTS)/signal_probe_test.c $(TESTS)/check.h \
		$(SRC)/core/signal_probe.c $(SRC)/core/signal_probe.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/signal_probe_test \
		$(TESTS)/signal_probe_test.c $(SRC)/core/signal_probe.c -lm
	$(Q)./$(BUILD)/signal_probe_test

check-lte-findings: $(TESTS)/lte_findings_test.c $(TESTS)/check.h \
		$(SRC)/tech/lte_findings.h $(SRC)/tech/lte_stats.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/lte_findings_test \
		$(TESTS)/lte_findings_test.c -lm
	$(Q)./$(BUILD)/lte_findings_test

check-lte-stats: $(TESTS)/lte_stats_test.c $(TESTS)/check.h \
		$(SRC)/tech/lte_stats.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/lte_stats_test \
		$(TESTS)/lte_stats_test.c -lm
	$(Q)./$(BUILD)/lte_stats_test

check-lte-confirm: $(TESTS)/lte_confirm_test.c $(TESTS)/check.h \
		$(SRC)/tech/lte_confirm.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/lte_confirm_test \
		$(TESTS)/lte_confirm_test.c -lm
	$(Q)./$(BUILD)/lte_confirm_test

check-suspect: $(TESTS)/survey_suspect_test.c $(TESTS)/check.h \
		$(SRC)/core/survey_suspect.h $(SRC)/core/reading_origin.h $(SRC)/core/clock_chain.h $(SRC)/core/survey_sweep.h $(SRC)/core/sdr_dsp.h \
		$(SRC)/core/band_plan.c $(SRC)/core/band_plan.h \
		$(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/survey_suspect_test \
		$(TESTS)/survey_suspect_test.c $(SRC)/core/band_plan.c -lm
	$(Q)./$(BUILD)/survey_suspect_test

# The sweep itself: the step plan, the fold, and what measuring a candidate
# adds up to. None of it is visible when it is wrong -- a gap between steps
# hides whatever transmits in it and the chart looks right -- so the arithmetic
# is the only place it can be caught.
check-survey-sweep: $(TESTS)/survey_sweep_test.c $(TESTS)/check.h \
		$(SRC)/core/survey_sweep.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/survey_sweep_test \
		$(TESTS)/survey_sweep_test.c -lm
	$(Q)./$(BUILD)/survey_sweep_test

# The startup sequence: find a reference, measure the crystal against it, and
# hold the answer at the gate. GSM first because only an FCCH-backed
# calibration enables the drift re-check, and a band of GSM costs seconds
# where a band of LTE costs minutes. The settle here is timed from the tuning
# and not from the request, which is the fault no capture can reach -- nothing
# in testfiles/ retunes (ADR-0012, ADR-0024).
check-startup-session: $(TESTS)/startup_session_test.c $(TESTS)/check.h \
		$(SRC)/runtime/startup_session.c $(SRC)/runtime/startup_session.h \
		$(SRC)/tech/scan_plan.h $(SRC)/runtime/calibration_gate.h \
		$(DSP_SRC) $(DSP_HDR) $(SRC)/core/ppm.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/startup_session_test \
		$(TESTS)/startup_session_test.c $(SRC)/runtime/startup_session.c \
		$(DSP_SRC) -lm
	$(Q)$(BUILD)/startup_session_test $(TEE)

# And its adapter: what a tuning the receiver refuses leads to.
check-startup-runtime: $(TESTS)/startup_runtime_test.c $(TESTS)/check.h \
		$(SRC)/runtime/startup_runtime.c $(SRC)/runtime/startup_session.c \
		$(SRC)/runtime/receiver_borrow.c $(DSP_SRC) $(CORE_HDR) $(DSP_HDR)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/startup_runtime_test \
		$(TESTS)/startup_runtime_test.c $(SRC)/runtime/startup_runtime.c \
		$(SRC)/runtime/startup_session.c $(SRC)/runtime/receiver_borrow.c \
		$(DSP_SRC) -lm
	$(Q)./$(BUILD)/startup_runtime_test

# And the page's own way into it: Start and Scan GSM, over a made-up band.
PAGE_CAL_SRC=$(SRC)/runtime/calibration_reference.c \
	$(SRC)/runtime/calibration_runtime.c $(SRC)/runtime/calibration_apply.c \
	$(SRC)/runtime/startup_runtime.c $(SRC)/runtime/startup_session.c \
	$(SRC)/runtime/scan_runtime.c $(SRC)/runtime/gsm_runtime.c \
	$(SRC)/runtime/receiver_borrow.c $(SRC)/runtime/installation.c \
	$(SRC)/runtime/config.c $(SRC)/runtime/site_history.c \
	$(SRC)/runtime/options.c $(SRC)/runtime/debug_log.c
check-page-calibration: $(TESTS)/page_calibration_test.c $(TESTS)/check.h \
		$(PAGE_CAL_SRC) $(DSP_SRC) $(CORE_HDR) $(DSP_HDR)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/page_calibration_test \
		$(TESTS)/page_calibration_test.c $(PAGE_CAL_SRC) $(DSP_SRC) -lm
	$(Q)./$(BUILD)/page_calibration_test

# The survey's own state machine: which block is stale, when a step is over,
# what a confirmation pass asks about and concludes, what a watch reports.
# Every one of those used to be reachable only by running the program against
# a dongle and clicking (ADR-0012).
check-survey-session: $(TESTS)/survey_session_test.c $(TESTS)/check.h \
		$(SRC)/runtime/survey_session.c $(SRC)/runtime/survey_session.h \
		$(SRC)/core/survey_sweep.h $(SRC)/core/survey_carrier.h \
		$(SRC)/core/survey_confirm.h $(SRC)/core/survey_suspect.h $(SRC)/core/reading_origin.h $(SRC)/core/clock_chain.h \
		$(SRC)/runtime/site_history.c $(SRC)/runtime/site_history.h \
		$(SRC)/core/band_plan.c $(SRC)/core/band_plan.h \
		$(SRC)/core/signal_probe.c $(SRC)/core/sdr_dsp.c
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/survey_session_test \
		$(TESTS)/survey_session_test.c $(SRC)/runtime/survey_session.c \
		$(SRC)/runtime/site_history.c $(SRC)/core/band_plan.c $(SRC)/core/signal_probe.c \
		$(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/survey_session_test

# What the survey's runtime stands on, short of the receiver and the tabs.
HANDOFF_SRC=$(SRC)/runtime/survey_installation.c $(SRC)/runtime/survey_session.c \
	$(SRC)/runtime/survey_view_model.c $(SRC)/runtime/survey_record.c \
	$(SRC)/runtime/survey_store.c $(SRC)/runtime/installation.c \
	$(SRC)/runtime/config.c $(SRC)/runtime/site_history.c \
	$(SRC)/runtime/debug_log.c $(SRC)/runtime/options.c \
	$(SRC)/core/band_plan.c $(SRC)/core/signal_probe.c $(SRC)/core/sdr_dsp.c \
	$(SRC)/tech/gsm_dsp.c $(SRC)/tech/lte_dsp.c

check-survey-installation: $(TESTS)/survey_installation_test.c \
		$(TESTS)/check.h $(SRC)/runtime/survey_runtime.c \
		$(SRC)/runtime/drift_check.c $(SRC)/runtime/receiver_borrow.c \
		$(SRC)/runtime/calibration_apply.c \
		$(HANDOFF_SRC) $(CORE_HDR) $(DSP_HDR)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/survey_installation_test \
		$(TESTS)/survey_installation_test.c \
		$(SRC)/runtime/survey_runtime.c $(SRC)/runtime/drift_check.c \
		$(SRC)/runtime/receiver_borrow.c $(SRC)/runtime/calibration_apply.c \
		$(HANDOFF_SRC) -lm
	$(Q)./$(BUILD)/survey_installation_test

#: [Checks] the decode views' controls as a browser asks for them, and refusals
check-decode-controls: $(TESTS)/decode_controls_test.c $(TESTS)/check.h \
		$(SRC)/runtime/decode_controls.c $(SRC)/runtime/receiver_view_model.c $(CORE_HDR) $(DSP_HDR) \
		$(SRC)/tech/lte_sib1_session.c $(LTE_SI_SRC) \
		$(LTE_SIB1_SRC)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/decode_controls_test \
		$(TESTS)/decode_controls_test.c $(SRC)/runtime/decode_controls.c $(SRC)/runtime/receiver_view_model.c \
		$(SRC)/tech/lte_sib1_session.c $(LTE_SI_SRC) \
		$(LTE_SIB1_SRC) -lm
	$(Q)./$(BUILD)/decode_controls_test

#: [Checks] a signal picked off a waterfall, held, saved and reported on
check-signal-pick: $(TESTS)/signal_pick_test.c $(TESTS)/check.h \
		$(SRC)/runtime/signal_pick.c $(SRC)/runtime/signal_pick.h \
		$(SRC)/model/signal_report.h \
		$(SRC)/runtime/signal_analysis.c $(SRC)/runtime/signal_analysis.h \
		$(SRC)/core/signal_probe.c $(SRC)/core/signal_probe.h \
		$(SRC)/tech/srd_dsp.c $(SRC)/tech/srd_dsp.h \
		$(SRC)/core/sdr_dsp.c $(SRC)/core/sdr_dsp.h \
		$(SRC)/core/iq_ring.c $(SRC)/core/iq_ring.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -pthread -o $(BUILD)/signal_pick_test \
		$(TESTS)/signal_pick_test.c $(SRC)/runtime/signal_pick.c \
		$(SRC)/runtime/signal_analysis.c $(SRC)/core/signal_probe.c \
		$(SRC)/tech/srd_dsp.c $(SRC)/core/sdr_dsp.c $(SRC)/core/iq_ring.c \
		-lm -pthread
	$(Q)./$(BUILD)/signal_pick_test

#: [Checks] choosing what to calibrate against, and what it leaves behind
check-calibration-reference: $(TESTS)/calibration_reference_test.c \
		$(TESTS)/check.h $(SRC)/runtime/calibration_reference.c \
		$(CORE_HDR) $(DSP_HDR)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/calibration_reference_test \
		$(TESTS)/calibration_reference_test.c \
		$(SRC)/runtime/calibration_reference.c -lm
	$(Q)./$(BUILD)/calibration_reference_test

#: [Checks] the survey's controls as a browser asks for them, and where a candidate goes next
check-survey-handoff: $(TESTS)/survey_handoff_test.c $(TESTS)/check.h \
		$(SRC)/runtime/survey_controls.c \
		$(SRC)/runtime/survey_handoff.c $(SRC)/runtime/survey_runtime.c $(SRC)/runtime/receiver_borrow.c \
		$(HANDOFF_SRC) $(CORE_HDR) $(DSP_HDR)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/survey_handoff_test \
		$(TESTS)/survey_handoff_test.c $(SRC)/runtime/survey_handoff.c \
		$(SRC)/runtime/survey_controls.c \
		$(SRC)/runtime/survey_runtime.c $(SRC)/runtime/receiver_borrow.c $(HANDOFF_SRC) -lm
	$(Q)./$(BUILD)/survey_handoff_test

# The arithmetic behind every chart's zoom and pan, out of the page and into
# node alone: no browser, no server.
#: [Checks] every chart's zoom, pan and clamp arithmetic (needs node)
check-freq-window: $(TESTS)/freq_window_test.mjs web/lib/freqwindow.js
	@if ! command -v node >/dev/null 2>&1; then \
		printf '  %-56s %s\n' "every chart's zoom and pan" \
			"SKIPPED: no node"; exit 0; fi; \
	CHECK_TALLY=$(CHECK_TALLY) node $(TESTS)/freq_window_test.mjs

#: [Checks] waterfall rows through a retune, a log and its picked row, text in tables (needs node)
check-page-data: $(TESTS)/page_data_test.mjs web/lib/waterfall.js \
		web/lib/log.js web/lib/table.js web/lib/format.js
	@if ! command -v node >/dev/null 2>&1; then \
		printf '  %-56s %s\n' "the page's rows and logs" \
			"SKIPPED: no node"; exit 0; fi; \
	CHECK_TALLY=$(CHECK_TALLY) node $(TESTS)/page_data_test.mjs

#: [Checks] every field a view reads is one its message says, and the reverse (needs node)
check-page-contract: $(TESTS)/page_contract_test.mjs \
		$(SRC)/server/viewer_message.c $(SRC)/server/viewer_link.c web/viewer.js web/wire.js \
		$(wildcard web/lib/*.js) $(wildcard web/views/*.js)
	@if ! command -v node >/dev/null 2>&1; then \
		printf '  %-56s %s\n' "what the page reads is what is sent" \
			"SKIPPED: no node"; exit 0; fi; \
	CHECK_TALLY=$(CHECK_TALLY) node $(TESTS)/page_contract_test.mjs

# One command that says whether the tree is sound, for agents and for people.
# ADR-0012: every decision must be reachable by a check that needs no
# receiver and nobody watching -- and reaching them has to be one step, or
# it will not be done.
#
# Each suite prints one line saying what it covers and how much it proved, and
# appends its counts to CHECK_TALLY so the total below is real rather than a
# claim. Sub-makes rather than prerequisites, so the sections stay in order.
# Who borrowed the receiver's tuning, and in what order they give it back.
# Nine views each restored their own frequency and no rule connected them, so
# an out-of-order return was expressible and silent. Plain integers here, so
# the ordering is reachable without a receiver (ADR-0012).
check-receiver-lease: $(TESTS)/receiver_lease_test.c $(TESTS)/check.h \
		$(SRC)/runtime/receiver_lease.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/receiver_lease_test \
		$(TESTS)/receiver_lease_test.c -lm
	$(Q)./$(BUILD)/receiver_lease_test

# The order is the schedule, and it is measured.
#
# `make -j` starts targets in the order they appear here, so the longest one
# has to go first or its tail is added to the end of the run instead of
# overlapping it. Measured serially, the units are 166 s of work of which
# `check-signal-probe` alone is 54 -- and with it late in the list the units
# phase took **74 s** against a floor of 54, so twenty of those seconds were
# the pole starting last. Longest-processing-time-first is the whole of the
# fix.
#
# Re-measure after adding a slow suite:
#
#   for r in $(CHECK_UNITS); do /usr/bin/time -f "%e $$r" $(MAKE) $$r; done
#
CHECK_UNITS=check-signal-probe check-scripted-runs check-layers check-no-graphics check-signal-frame check-receiver-runtime check-frame-advance check-block-loop check-viewer-session check-loop-watch check-scope-view-model check-receiver-view-model check-gsm-view-model check-adsb-view-model check-tetra-view-model check-srd-view-model check-lte-view-model check-settings-view-model check-settings-apply check-gps-calibration check-gps-view check-calibration-view-model check-survey-view-model check-fm-view-model check-web-layout check-websocket check-viewer-link check-viewer-message check-json-writer check-process-cpu check-viewer-command check-tetra-session check-lte-dsp \
	check-fm-dsp check-lte-mib check-gsm-session check-fm-session \
	check-lte-session check-survey-session check-startup-session check-page-calibration check-startup-runtime \
	check-gsm-dsp check-rds \
	check-lte-scan check-wifi-dsss check-wifi-ofdm check-wifi-stream check-wifi-frame check-wifi-session check-wifi-scan-session check-wifi-pcap check-wifi-view-model check-wifi-view check-wifi-listen check-nr-dsp check-nr-mib check-nr-control check-nr-shared check-nr-sib1 check-nr-sib1-message check-nr-whose check-nr-scan-session check-nr-scan check-nr-view check-nr-view-model check-tetra-dsp check-srd-dsp check-srd-frame check-srd-record check-srd-session check-adsb-session \
	check-sdr-dsp check-sample-format check-survey-store check-survey-record \
	check-lte-transport check-lte-turbo check-lte-control check-lte-remove check-lte-sib1 check-lte-sib1-message check-lte-si-message check-lte-sib1-session check-lte-sib1-borrow check-lte-scan-session check-lte-whose check-options check-tetra-sync \
	check-gsm-bcch check-adsb-dsp check-suspect check-acquisition check-iq-ring check-config \
	check-signal-findings check-signal-analysis check-device-backend check-soapy-backend check-site-history \
	check-installation check-survey-installation check-survey-handoff check-decode-controls check-calibration-reference check-signal-pick check-calibration check-device-profile \
	check-survey-carrier check-scan check-survey-sweep check-survey-bands \
	check-lte-confirm check-lte-findings check-capture-sidecar \
	check-probe-capture check-probe-sources check-touched-picks \
	check-band-plan check-debug-log check-adsb-analysis \
	check-fm-scan check-fm-scan-session check-freq-window check-page-data check-page-contract check-survey-confirm \
	check-gsm-continuity check-receiver-lease check-lte-stats \
	check-reading-origin check-clock-chain check-lte-chain-analysis \
	check-add-argument check-make-help TALLY=$(BUILD)/check-tally

TALLY=$(BUILD)/check-tally

# How many suites at once.
#
# The units share nothing: each compiles its own binary from its own sources
# and runs it, with no fixture, no port and no temporary path in common. The
# two things they do share are handled rather than assumed.
#
# **The terminal** -- `--output-sync=target` buffers each suite's output and
# emits it whole, so the report still reads as a report. Without it the lines
# interleave mid-word and a failure can be sawn in half, which is worse than
# slow.
#
# **The tally** -- each suite appends one short line through `CHECK_TALLY`,
# with a single `fopen("a")`/`fprintf`/`fclose`, so it reaches the kernel as
# one `write()` under `O_APPEND` and the kernel serialises those for a regular
# file. And the failure mode is visible rather than silent: the summary counts
# suites as **lines** in that file, so a lost or torn line comes out as a
# wrong suite count in the last line of the report.
#
# Serial, this gate was **242 s** on an eight-core machine -- and 242 s again
# with nothing changed, because every `check-*` is a phony name, so make
# rebuilds all 56 binaries every run and `sdr_dsp.c` alone is compiled fifteen
# times. Parallelism does not fix that; it divides it.
#
# **Half the cores, not all of them, and that is measured.** These suites
# stream large float arrays and saturate memory bandwidth long before they run
# out of cores, so past a point another job makes every running job slower.
# The units phase on this eight-core machine, twice each where it mattered:
#
#   -j2  88 s     -j4  66 s, 66 s     -j8  72 s, 72 s     -j16  78 s
#   -j3  71 s     -j5  68 s           -j12 75 s
#
# So `nproc` is the wrong default and `nproc/2` is about right. Override it if
# a machine says otherwise -- `make CHECK_JOBS=8 check` -- and re-measure
# rather than assuming, because the shape of that curve is a property of the
# memory subsystem and not of this Makefile.
CHECK_JOBS?=$(shell echo $$(( $$(nproc 2>/dev/null || echo 4) / 2 )) )
ifeq ($(CHECK_JOBS),0)
CHECK_JOBS=1
endif

# `check-pipelines` is in the pool rather than after it, and first in it.
#
# It was a phase of its own, run serially once the units were done, so its
# 29 s was added to the end of the run: 66 + 29 = 95. As one more job among
# the units it overlaps them and the pair takes **70 s**. It goes first for
# the same reason the slowest unit does -- it is the second-longest thing
# here, and a long job started late is a tail nothing can hide.
#
# What that cost is the two section headings. They said which kind of check
# was which, and with the pool interleaving them they would have been a
# promise the order does not keep -- which is worse than not having them.
# Every suite still says what it covers on its own line.
#: [Gate] every suite below, no receiver
check: sdrprobe
	@CHECK_JOBS=$(CHECK_JOBS) scripts/run_check.sh $(CHECK_UNITS)

#: [Gate] the DSP suites alone
check-dsp: check-sdr-dsp check-gsm-dsp check-adsb-dsp check-lte-dsp \
	check-lte-mib check-band-plan check-srd-dsp

# The checks that cover what changed, and a count of what was skipped. The
# full suite is the gate on push; this is what to run while working. What a
# suite covers is its prerequisites here plus what the compiler says it
# includes. FILES overrides what git thinks changed.
#: [Gate] only the suites covering what git says changed, and a count of what it skipped (FILES= overrides git)
check-touched:
	$(Q)CHECK_JOBS=$(CHECK_JOBS) python3 scripts/check_touched.py $(FILES)

# The page is built first because gcc cannot list the includes of a suite whose
# generated header is not there yet, as on a fresh clone.
#: [Checks] a changed file picks the suites that cover it
check-touched-picks: scripts/check_touched.py Makefile | $(BUILD)/viewer_page.h
	$(Q)CHECK_JOBS=$(CHECK_JOBS) CHECK_TALLY=$(CHECK_TALLY) python3 scripts/check_touched.py --self-test

# White-box diagnostic walk through the GSM SCH chain (not a unit test). It
# compiles gsm_dsp.c in (to reach its statics), so it links only sdr_dsp.c.
FILE ?= testfiles/gsm_arfcn_69.bin
FILE_FM_FILTER ?= testfiles/fm_rds_tsf.bin
RATE_FM_FILTER ?= 2048000

# Rectangular against shaped biphase filter, over the same samples at a sweep
# of added noise. Answers whether the theoretical decibel is worth having.
#: RDS: which biphase filter, over the same samples (FILE_FM_FILTER=)
probe-fm-filter: scripts/fm_filter_probe.c $(PROBE_HDR) $(SRC)/tech/fm_dsp.c $(SRC)/tech/fm_dsp.h \
		$(SRC)/tech/rds.c $(SRC)/tech/rds.h $(SRC)/core/sdr_dsp.c $(SRC)/core/sdr_dsp.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/fm_filter_probe \
		scripts/fm_filter_probe.c $(SRC)/tech/fm_dsp.c $(SRC)/tech/rds.c \
		$(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/fm_filter_probe $(FILE_FM_FILTER) $(RATE_FM_FILTER)

check-lte-turbo: $(TESTS)/lte_turbo_test.c $(TESTS)/check.h \
		$(SRC)/tech/lte_turbo.c $(SRC)/tech/lte_turbo.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/lte_turbo_test \
		$(TESTS)/lte_turbo_test.c $(SRC)/tech/lte_turbo.c -lm
	$(Q)./$(BUILD)/lte_turbo_test

check-tetra-dsp: $(TESTS)/tetra_dsp_test.c $(TESTS)/check.h \
		$(SRC)/tech/tetra_dsp.c $(SRC)/tech/tetra_dsp.h \
		$(SRC)/core/signal_probe.c $(SRC)/core/signal_probe.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/tetra_dsp_test \
		$(TESTS)/tetra_dsp_test.c $(SRC)/tech/tetra_dsp.c \
		$(SRC)/core/signal_probe.c -lm
	$(Q)./$(BUILD)/tetra_dsp_test

check-srd-dsp: $(TESTS)/srd_dsp_test.c $(TESTS)/check.h $(SRC)/tech/srd_frame.h \
		$(SRC)/tech/srd_dsp.c $(SRC)/tech/srd_dsp.h \
		$(SRC)/core/sdr_dsp.c $(SRC)/core/sdr_dsp.h \
		$(SRC)/core/signal_probe.c $(SRC)/core/signal_probe.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/srd_dsp_test \
		$(TESTS)/srd_dsp_test.c $(SRC)/tech/srd_dsp.c \
		$(SRC)/core/sdr_dsp.c $(SRC)/core/signal_probe.c -lm
	$(Q)./$(BUILD)/srd_dsp_test

check-srd-frame: $(TESTS)/srd_frame_test.c $(TESTS)/check.h \
		$(SRC)/tech/srd_frame.c $(SRC)/tech/srd_frame.h \
		$(SRC)/tech/srd_dsp.c $(SRC)/tech/srd_dsp.h \
		$(SRC)/core/sdr_dsp.c $(SRC)/core/sdr_dsp.h \
		$(SRC)/core/signal_probe.c $(SRC)/core/signal_probe.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/srd_frame_test \
		$(TESTS)/srd_frame_test.c $(SRC)/tech/srd_frame.c \
		$(SRC)/tech/srd_dsp.c $(SRC)/core/sdr_dsp.c $(SRC)/core/signal_probe.c -lm
	$(Q)./$(BUILD)/srd_frame_test

check-srd-record: $(TESTS)/srd_record_test.c $(TESTS)/check.h \
		$(SRC)/tech/srd_record.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/srd_record_test \
		$(TESTS)/srd_record_test.c -lm
	$(Q)./$(BUILD)/srd_record_test

check-srd-session: $(TESTS)/srd_session_test.c $(TESTS)/check.h \
		$(SRC)/tech/srd_session.c $(SRC)/tech/srd_session.h \
		$(SRC)/tech/srd_dsp.c $(SRC)/tech/srd_dsp.h \
		$(SRC)/tech/srd_frame.c $(SRC)/tech/srd_frame.h \
		$(SRC)/core/sdr_dsp.c $(SRC)/core/sdr_dsp.h \
		$(SRC)/core/signal_probe.c $(SRC)/core/signal_probe.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/srd_session_test \
		$(TESTS)/srd_session_test.c $(SRC)/tech/srd_session.c \
		$(SRC)/tech/srd_dsp.c $(SRC)/tech/srd_frame.c $(SRC)/core/sdr_dsp.c \
		$(SRC)/core/signal_probe.c -lm
	$(Q)./$(BUILD)/srd_session_test

check-tetra-sync: $(TESTS)/tetra_sync_test.c $(TESTS)/check.h \
		$(SRC)/tech/tetra_sync.c $(SRC)/tech/tetra_sync.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/tetra_sync_test \
		$(TESTS)/tetra_sync_test.c $(SRC)/tech/tetra_sync.c -lm
	$(Q)./$(BUILD)/tetra_sync_test

check-lte-transport: $(TESTS)/lte_transport_test.c $(TESTS)/check.h \
		$(SRC)/tech/lte_transport.c $(SRC)/tech/lte_transport.h \
		$(SRC)/tech/lte_turbo.c $(SRC)/tech/lte_turbo.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/lte_transport_test \
		$(TESTS)/lte_transport_test.c $(SRC)/tech/lte_transport.c \
		$(SRC)/tech/lte_turbo.c -lm
	$(Q)./$(BUILD)/lte_transport_test

check-lte-control: $(TESTS)/lte_control_test.c $(TESTS)/check.h \
		$(SRC)/tech/lte_control.c $(SRC)/tech/lte_control.h \
		$(SRC)/tech/lte_mib.c $(SRC)/tech/lte_mib.h $(SRC)/tech/lte_gold.h $(SRC)/tech/lte_convolutional.h \
		$(SRC)/tech/lte_turbo.c $(SRC)/tech/lte_turbo.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/lte_control_test \
		$(TESTS)/lte_control_test.c $(SRC)/tech/lte_control.c \
		$(SRC)/tech/lte_mib.c $(SRC)/tech/lte_turbo.c -lm
	$(Q)./$(BUILD)/lte_control_test

check-lte-remove: $(TESTS)/lte_remove_test.c $(TESTS)/check.h \
		$(SRC)/tech/lte_remove.c $(SRC)/tech/lte_remove.h \
		$(SRC)/tech/lte_block_code.h $(SRC)/tech/lte_session.c $(SRC)/tech/lte_measure.c \
		$(SRC)/tech/lte_session.h $(SRC)/tech/lte_measure.h $(SRC)/tech/lte_hold.c \
		$(SRC)/tech/lte_hold.h $(SRC)/tech/lte_dsp.c $(SRC)/tech/lte_dsp.h \
		$(SRC)/tech/lte_mib.c $(SRC)/tech/lte_mib.h $(SRC)/core/sdr_dsp.c \
		$(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/lte_remove_test \
		$(TESTS)/lte_remove_test.c $(SRC)/tech/lte_remove.c \
		$(SRC)/tech/lte_session.c $(SRC)/tech/lte_measure.c $(SRC)/tech/lte_hold.c \
		$(SRC)/tech/lte_dsp.c $(SRC)/tech/lte_mib.c \
		$(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/lte_remove_test

check-lte-sib1: $(TESTS)/lte_sib1_test.c $(TESTS)/check.h $(LTE_SIB1_SRC) \
		$(LTE_SIB1_HDR)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/lte_sib1_test \
		$(TESTS)/lte_sib1_test.c $(LTE_SIB1_SRC) -lm
	$(Q)./$(BUILD)/lte_sib1_test

check-lte-sib1-message: $(TESTS)/lte_sib1_message_test.c $(TESTS)/check.h \
		$(SRC)/tech/lte_sib1_message.c $(SRC)/tech/lte_sib1_message.h \
		$(SRC)/tech/packed_bits.h $(SRC)/tech/si_schedule.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/lte_sib1_message_test \
		$(TESTS)/lte_sib1_message_test.c $(SRC)/tech/lte_sib1_message.c
	$(Q)./$(BUILD)/lte_sib1_message_test

check-lte-si-message: $(TESTS)/lte_si_message_test.c $(TESTS)/check.h \
		$(LTE_SI_SRC) $(LTE_SI_HDR) $(SRC)/model/si_list.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/lte_si_message_test \
		$(TESTS)/lte_si_message_test.c $(LTE_SI_SRC)
	$(Q)./$(BUILD)/lte_si_message_test

check-lte-sib1-session: $(TESTS)/lte_sib1_session_test.c $(TESTS)/check.h \
		$(SRC)/tech/lte_sib1_session.c $(SRC)/tech/lte_sib1_session.h \
		$(SRC)/tech/lte_sib1_message.h $(SRC)/tech/lte_sib1.h \
		$(SRC)/tech/lte_si_message.h $(SRC)/tech/si_schedule.c $(SRC)/tech/si_schedule.h \
		$(SRC)/tech/lte_control.h $(SRC)/tech/lte_session.h $(SRC)/tech/lte_measure.h $(SRC)/tech/lte_hold.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/lte_sib1_session_test \
		$(TESTS)/lte_sib1_session_test.c $(SRC)/tech/lte_sib1_session.c \
		$(SRC)/tech/si_schedule.c
	$(Q)./$(BUILD)/lte_sib1_session_test

check-lte-sib1-borrow: $(TESTS)/lte_sib1_borrow_test.c $(TESTS)/check.h $(TESTS)/lte_si_stub.h \
		$(SRC)/runtime/lte_sib1_runtime.c $(SRC)/runtime/receiver_borrow.c \
		$(SRC)/tech/lte_sib1_session.c $(SRC)/tech/si_schedule.c $(CORE_HDR) $(DSP_HDR)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/lte_sib1_borrow_test \
		$(TESTS)/lte_sib1_borrow_test.c $(SRC)/runtime/lte_sib1_runtime.c \
		$(SRC)/runtime/receiver_borrow.c $(SRC)/tech/lte_sib1_session.c \
		$(SRC)/tech/si_schedule.c -lm
	$(Q)./$(BUILD)/lte_sib1_borrow_test

check-lte-whose: $(TESTS)/lte_whose_test.c $(TESTS)/check.h $(TESTS)/lte_si_stub.h \
		$(SRC)/tech/lte_scan_session.c $(SRC)/runtime/lte_runtime.c \
		$(SRC)/runtime/lte_sib1_runtime.c $(SRC)/runtime/receiver_borrow.c \
		$(SRC)/tech/lte_sib1_session.c $(SRC)/tech/si_schedule.c $(CORE_HDR) $(DSP_HDR)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/lte_whose_test \
		$(TESTS)/lte_whose_test.c $(SRC)/tech/lte_scan_session.c \
		$(SRC)/runtime/lte_runtime.c \
		$(SRC)/runtime/lte_sib1_runtime.c $(SRC)/runtime/receiver_borrow.c \
		$(SRC)/tech/lte_sib1_session.c $(SRC)/tech/si_schedule.c -lm
	$(Q)./$(BUILD)/lte_whose_test

#: walk the GSM SCH chain, stage by stage (FILE=)
probe-gsm-chain: scripts/gsm_chain_probe.c $(PROBE_HDR) $(SRC)/tech/gsm_dsp.c $(SRC)/tech/gsm_dsp.h \
		$(SRC)/core/sdr_dsp.c $(SRC)/core/sdr_dsp.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/gsm_chain_probe \
		scripts/gsm_chain_probe.c $(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/gsm_chain_probe $(FILE)

# White-box diagnostic walk through the ADS-B Mode S decode chain.
FILE_ADSB ?= testfiles/adsb_modes1.bin
#: walk the Mode S chain, stage by stage (FILE_ADSB=)
probe-adsb-chain: scripts/adsb_chain_probe.c $(PROBE_HDR) $(SRC)/tech/adsb_dsp.c $(SRC)/tech/adsb_dsp.h \
		$(SRC)/core/sdr_dsp.c $(SRC)/core/sdr_dsp.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/adsb_chain_probe \
		scripts/adsb_chain_probe.c $(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/adsb_chain_probe $(FILE_ADSB)

# White-box diagnostic walk through the LTE cell search and broadcast channel.
FILE_LTE ?= testfiles/lte_b20_pci28.bin
FILE_NBIOT ?= captures/nbiot.bin
#: is there NB-IoT here? (FILE_NBIOT=, or --self-test)
probe-nbiot: scripts/nbiot_gate.c $(PROBE_HDR) $(SRC)/tech/lte_dsp.h \
		$(SRC)/core/sdr_dsp.c
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/nbiot_gate \
		scripts/nbiot_gate.c $(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/nbiot_gate $(FILE_NBIOT)

#: walk the LTE chain over a capture, single-cell beside multi-cell (FILE_LTE=)
probe-lte-chain: scripts/lte_chain_probe.c $(PROBE_HDR) $(SRC)/tech/lte_dsp.c $(SRC)/tech/lte_dsp.h \
		$(SRC)/tech/lte_mib.c $(SRC)/tech/lte_mib.h $(SRC)/tech/lte_gold.h $(SRC)/tech/lte_convolutional.h \
		$(SRC)/tech/lte_chain_analysis.c $(SRC)/tech/lte_chain_analysis.h \
		$(SRC)/tech/lte_session.c $(SRC)/tech/lte_measure.c $(SRC)/tech/lte_hold.c $(SRC)/tech/lte_remove.c $(SRC)/tech/lte_session.h $(SRC)/tech/lte_measure.h $(SRC)/tech/lte_hold.h \
		$(SRC)/core/sdr_dsp.c
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/lte_chain_probe \
		scripts/lte_chain_probe.c $(SRC)/tech/lte_chain_analysis.c \
		$(SRC)/tech/lte_session.c $(SRC)/tech/lte_measure.c $(SRC)/tech/lte_hold.c $(SRC)/tech/lte_remove.c $(SRC)/tech/lte_mib.c \
		$(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/lte_chain_probe $(FILE_LTE)

RATE_SIB1 ?= 15360000
#: SIB1 in a whole-cell recording, block by block (FILE_SIB1= RATE_SIB1= SHOW_SIB1=identity)
probe-lte-sib1: scripts/lte_sib1_probe.c $(PROBE_HDR) $(LTE_SIB1_SRC) \
		$(LTE_SIB1_HDR) $(SRC)/tech/lte_mib.c $(SRC)/tech/lte_mib.h \
		$(SRC)/tech/lte_sib1_message.c $(SRC)/tech/lte_sib1_message.h \
		$(SRC)/tech/packed_bits.h $(SRC)/core/sdr_dsp.c
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/lte_sib1_probe \
		scripts/lte_sib1_probe.c $(LTE_SIB1_SRC) $(SRC)/tech/lte_mib.c \
		$(SRC)/tech/lte_sib1_message.c $(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/lte_sib1_probe $(FILE_SIB1) $(RATE_SIB1) $(SHOW_SIB1)

# Where the two-cell fixture stops separating two cells, and whether that is a
# property of the fixture or of one draw of its interfering traffic. Built
# from the check's own translation unit, with the module compiled in rather
# than linked, so it reaches the per-root scores -- and so it cannot drift
# from the conditions the suite runs under, which is how an earlier standalone
# harness came to report zero cells at every level.
#   MODE_TWO_CELL=--seeds      the rate over many draws of the traffic
#   MODE_TWO_CELL=--fixture    which stage of the fixture two compilers differ at
#   MODE_TWO_CELL=--diagnose   what a copy of the fixture leaves out
MODE_TWO_CELL ?= --seeds
#: the two-cell fixture over forty draws of its traffic (MODE_TWO_CELL=--fixture hashes it stage by stage)
probe-two-cell: $(TESTS)/lte_dsp_test.c $(TESTS)/two_cell_sweep.inc \
		$(TESTS)/check.h $(SRC)/tech/lte_dsp.c $(SRC)/tech/lte_dsp.h \
		$(SRC)/tech/lte_mib.c $(SRC)/tech/lte_mib.h $(SRC)/tech/lte_gold.h $(SRC)/tech/lte_convolutional.h \
		$(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) -Wno-unused-function $(SRC_INC) -I$(TESTS) \
		-DLTE_TWO_CELL_SWEEP -o $(BUILD)/two_cell_sweep \
		$(TESTS)/lte_dsp_test.c $(SRC)/tech/lte_mib.c -lm
	$(Q)./$(BUILD)/two_cell_sweep $(MODE_TWO_CELL) $(SEEDS_TWO_CELL)

# What the DSP costs per sample block, against the 65.5 ms one block covers.
# BENCH_ARCH=-march=native answers the SIMD question by measuring it: the
# default build has no -march, so the compiler targets the baseline ISA.
BENCH_ARCH ?=
# What technology is a capture, and on what grid? Two model-free measurements
# and a conclusion, for a signal nothing here can demodulate.
FILE_PERIODICITY?=testfiles/lte_b20_pci28.bin
RATE_PERIODICITY?=1920000
# Where a survey's noise floor reaches, so the candidate threshold can be
# chosen rather than inherited (ADR-0013). Pure noise through the real
# transform and the real fold; a survey of nothing should report nothing.
DRAWS ?= 6
#: what a survey of nothing reports, at every fold depth (DRAWS=)
probe-survey-threshold: scripts/survey_threshold_probe.c $(SRC)/core/sdr_dsp.c \
		$(SRC)/core/sdr_dsp.h $(SRC)/core/survey_sweep.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/survey_threshold_probe \
		scripts/survey_threshold_probe.c $(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/survey_threshold_probe $(DRAWS)

# What signal_probe says about a capture, at a signal and at its controls.
# The shape is signal-against-controls because a measurement at one frequency
# is a number and the same measurement where nothing should be is what makes
# it evidence.
FILE_SIGNAL?=testfiles/carrier_75000_bare.bin
RATE_SIGNAL?=2000000
AT_SIGNAL?=300000
CONTROLS_SIGNAL?=-200000,600000
CHANNEL_SIGNAL?=20000
SEARCH_SIGNAL?=0
GUARD_SIGNAL?=150000
# How much of the capture to use. The answer depends on it: a fixed-frequency
# mix cannot follow a drifting carrier, so the standing fraction falls as the
# observation lengthens.
PAIRS_SIGNAL?=0
# Every coherent tone in a GSM channel, and which of them is the FCCH.
# signal_probe cannot answer this: inside an occupied 200 kHz carrier
# everything is modulated energy, so it reports "a modulated carrier" wherever
# it is pointed. The FCCH is the coherent thing, not the loudest, and this is
# the detector that knows the difference -- swept, with a narrow search at
# each step, because the shipping one picks one winner over 50 kHz.
#: every coherent tone in a GSM channel, and which is the FCCH (FILE_FCCH= RATE_FCCH= CARRIER_FCCH=)
probe-fcch: scripts/fcch_probe.c $(PROBE_HDR) $(SRC)/tech/gsm_dsp.c $(SRC)/tech/gsm_dsp.h \
		$(SRC)/core/sdr_dsp.c
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/fcch_probe \
		scripts/fcch_probe.c $(SRC)/tech/gsm_dsp.c \
		$(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/fcch_probe $(FILE_FCCH) $(RATE_FCCH) $(CARRIER_FCCH) \
		$(SPAN_FCCH) $(STEP_FCCH) $(HALF_FCCH)

#: on air, or noise? a signal measured against its own controls (FILE_SIGNAL= AT_SIGNAL= CONTROLS_SIGNAL=)
probe-signal: scripts/signal_report.c $(PROBE_HDR) $(SRC)/core/signal_probe.c \
		$(SRC)/core/signal_probe.h $(SRC)/core/sdr_dsp.c $(SRC)/core/sdr_dsp.h \
		$(SRC)/core/device_profile.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/signal_report \
		scripts/signal_report.c $(SRC)/core/signal_probe.c $(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/signal_report $(FILE_SIGNAL) $(RATE_SIGNAL) \
		$(AT_SIGNAL) $(CONTROLS_SIGNAL) $(CHANNEL_SIGNAL) \
		$(SEARCH_SIGNAL) $(GUARD_SIGNAL) $(PAIRS_SIGNAL)

# Where the transmissions are in a capture, and what they are. probe-signal
# answers neither for a transmitter that speaks once a second: it reads a
# fixed prefix of the file, and so does every function it calls, so a press
# at 1.078 s is outside all three windows. This walks the whole capture,
# groups what it finds into transmissions, and then hands one of them to the
# same shipping measurements -- alongside an equal window at t = 0, which is
# the control and is what probe-signal is really reporting on.
FILE_OOK?=testfiles/carrier_75000_bare.bin
RATE_OOK?=2000000
# How far a chunk's strongest bin must stand over that chunk's own median bin
# before the chunk counts as holding something. A 1024-bin transform of noise
# reads about 12 dB by itself, so the bar has to clear that with room.
FLOOR_OOK?=25
# The silence that separates two transmissions rather than dividing one. A
# press holds preamble and data sections with brief gaps inside it.
GAP_OOK?=0.050
CHANNEL_OOK?=50000
GUARD_OOK?=50000
BUCKET_OOK?=10
RUNS_OOK?=48
#: where the transmissions are in a capture, and what modulation they carry (FILE_OOK=)
probe-ook: scripts/ook_report.c $(PROBE_HDR) $(SRC)/core/signal_probe.c $(SRC)/core/signal_probe.h \
		$(SRC)/core/sdr_dsp.c $(SRC)/core/sdr_dsp.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/ook_report \
		scripts/ook_report.c $(SRC)/core/signal_probe.c $(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/ook_report $(FILE_OOK) $(RATE_OOK) $(FLOOR_OOK) \
		$(GAP_OOK) $(CHANNEL_OOK) $(GUARD_OOK) $(BUCKET_OOK) $(RUNS_OOK)

# One SRD capture through the shipping decode chain, every stage shown.
# probe-ook stops at the envelope, which is the Probe-context question; this
# carries on into chips, Manchester violations and frames. The chip-period
# sweep is the point: a mode-finding heuristic returns one number whether or
# not it is right.
FILE_SRD?=testfiles/srd_remote_control_fsk.bin
RATE_SRD?=2000000
#: and what they say: runs, chips, violations, frames (FILE_SRD=)
probe-srd: scripts/srd_report.c $(PROBE_HDR) $(SRC)/tech/srd_dsp.c $(SRC)/tech/srd_dsp.h \
		$(SRC)/tech/srd_frame.c $(SRC)/tech/srd_frame.h $(SRC)/core/signal_probe.c \
		$(SRC)/core/signal_probe.h $(SRC)/core/sdr_dsp.c $(SRC)/core/sdr_dsp.h
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/srd_report \
		scripts/srd_report.c $(SRC)/tech/srd_dsp.c $(SRC)/tech/srd_frame.c \
		$(SRC)/core/signal_probe.c $(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/srd_report $(FILE_SRD) $(RATE_SRD)

# Is there a clock-coherent tone at this frequency, and whose clock is it?
# Written a dozen times as a one-liner in one afternoon; the numbers belong in
# a ticket rather than a transcript. Needs a receiver.
#: is a clock-coherent tone at this frequency, and whose clock? Needs a receiver (FREQ_TONE= APPLIED_TONE=)
probe-tone: scripts/tone_probe.sh sdrprobe
	$(Q)FREQ_TONE=$(FREQ_TONE) SPAN_TONE=$(SPAN_TONE) PPM_TONE=$(PPM_TONE) \
		APPLIED_TONE=$(APPLIED_TONE) DWELL_TONE=$(DWELL_TONE) \
		WINDOW_TONE=$(WINDOW_TONE) ./scripts/tone_probe.sh

#: which of these nominal frequencies carry a tone clocked by this receiver? Needs a receiver (NOMINALS=)
probe-artifacts: scripts/artifact_sweep.sh sdrprobe
	$(Q)NOMINALS="$(NOMINALS)" GAIN_ARTIFACTS=$(GAIN_ARTIFACTS) \
		PPM_ARTIFACTS=$(PPM_ARTIFACTS) SPAN_ARTIFACTS=$(SPAN_ARTIFACTS) \
		DWELL_ARTIFACTS=$(DWELL_ARTIFACTS) LABEL_ARTIFACTS="$(LABEL_ARTIFACTS)" \
		./scripts/artifact_sweep.sh

#: the 5G cells in a recording at its band's rate, look by look (FILE_NR= FREQ_NR= PERIODS_NR=)
probe-nr: scripts/nr_probe.c $(PROBE_HDR) $(NR_SIB1_HDR) \
		$(SRC)/tech/nr_dsp.c $(SRC)/tech/nr_dsp.h $(SRC)/tech/nr_mib.c \
		$(SRC)/tech/nr_mib.h $(SRC)/tech/nr_polar.c $(SRC)/tech/nr_polar.h \
		$(SRC)/tech/lte_dsp.c $(SRC)/tech/lte_dsp.h \
		$(SRC)/tech/lte_gold.h $(SRC)/core/sdr_dsp.c
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/nr_probe scripts/nr_probe.c \
		$(SRC)/tech/nr_dsp.c $(SRC)/tech/nr_mib.c $(SRC)/tech/nr_polar.c \
		$(SRC)/tech/lte_dsp.c \
		$(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/nr_probe $(FILE_NR) $(FREQ_NR) $(PERIODS_NR)

#: the WiFi frames in a 20 MS/s recording, and how far each attempt got (FILE_WIFI= SHOW_WIFI=names)
probe-wifi: scripts/wifi_probe.c $(PROBE_HDR) $(WIFI_SRC) $(WIFI_HDR) \
		$(SRC)/core/sdr_dsp.c
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/wifi_probe \
		scripts/wifi_probe.c $(WIFI_SRC) $(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/wifi_probe $(FILE_WIFI) $(SHOW_WIFI)

#: whose 5G cell it is, by SIB1, look by look, at 30.72 MS/s (FILE_NR= FREQ_NR= SHOW_SIB1=identity)
probe-nr-sib1: scripts/nr_sib1_probe.c $(PROBE_HDR) $(NR_SIB1_SRC) $(NR_SIB1_HDR)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/nr_sib1_probe \
		scripts/nr_sib1_probe.c $(NR_SIB1_SRC) -lm
	$(Q)./$(BUILD)/nr_sib1_probe $(FILE_NR) $(FREQ_NR) $(SHOW_SIB1)

#: LTE or 5G NR? which subcarrier spacing? (FILE_PERIODICITY=)
probe-periodicity: scripts/signal_periodicity.c $(PROBE_HDR) $(SRC)/core/signal_probe.c \
		$(SRC)/core/signal_probe.h $(SRC)/core/sdr_dsp.c
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) -o $(BUILD)/signal_periodicity \
		$(SRC_INC) scripts/signal_periodicity.c $(SRC)/core/signal_probe.c \
		$(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/signal_periodicity $(FILE_PERIODICITY) $(RATE_PERIODICITY)

# Every screen the program has, rendered to look at. A change that draws is not
# finished until somebody has seen it: check-web-layout measures boxes and
# cannot see a chart drawn wrong, a band button offering a band the receiver
# cannot reach, or a field that says N/A. All three shipped.
SCREEN_DIR?=$(BUILD)/screens
SCREEN_W?=1400
SCREEN_H?=900
# Every tab, or the ones named: make screens NAMES="calibration gsm". A change
# touches a tab or two; rendering the others costs a minute to learn nothing.
#: [Diagnostics] photograph the browser's tabs over captures into build/screens/ (NAMES="gsm lte")
screens: sdrprobe
	$(Q)node scripts/screens.mjs --out $(SCREEN_DIR) \
		--size $(SCREEN_W)x$(SCREEN_H) --names "$(NAMES)"

#: [Diagnostics] what `web` costs per subscription, live (SUBS_SERVE=, FFT_SERVE=)
bench-serve: sdrprobe
	$(Q)sh scripts/serve_cost.sh

#: [Diagnostics] what the DSP costs against the 65.5 ms a block covers (BENCH_ARCH=-march=native)
bench-dsp: scripts/dsp_bench.c $(PROBE_HDR) $(DSP_SRC) $(DSP_HDR)
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(BENCH_ARCH) $(SRC_INC) -o $(BUILD)/dsp_bench \
		scripts/dsp_bench.c $(DSP_SRC) -lm
	$(Q)./$(BUILD)/dsp_bench

# Point git at the version-controlled hooks in scripts/hooks/, so `git push`
# runs `make check` first. One setting, and the hook itself stays in the repo
# where it can be read and changed like anything else.
#: [Tools] run `make check` on every git push (once, per clone)
hooks:
	$(Q)git config core.hooksPath scripts/hooks
	@printf '  %-34s %s\n' "pre-push" \
		"installed; git push --no-verify skips it"

#: [Tools] remove both binaries and build/
clean:
	rm -rf sdrprobe $(BUILD)

.PHONY: help all check check-make-help $(CHECK_UNITS) hooks check-dsp probe-gsm-chain probe-adsb-chain probe-lte-chain probe-nbiot probe-two-cell probe-signal probe-ook probe-fcch probe-tone probe-artifacts probe-periodicity probe-nr probe-wifi probe-survey-threshold bench-dsp screens rescale-capture add-argument clean
