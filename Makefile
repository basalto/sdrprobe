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

# Asked once: as `=` they were asked again for every command.
CFLAGS:=$(CFLAGS)
LDLIBS:=$(LDLIBS)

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

# **Every source of the program and its suites is compiled once**, into an
# object that they link. A suite had its own compiler call over its own list until
# 2027-01-02: 791 compilations of 252 files in each gate, 448 s of them in
# series against 337 s of running what they built.
#
# What an object depends on is what the compiler says it read (-MD), so no rule
# lists a header, and there is no list to go stale. What it was built with is
# in the name of its folder: another CC or CFLAGS has objects of its own.
OBJ:=$(BUILD)/obj/$(shell { $(CC) --version; echo '$(CC) $(CFLAGS)'; } | \
	cksum | cut -d' ' -f1)
objects=$(patsubst %.c,$(OBJ)/%.o,$(sort $(1)))
.DELETE_ON_ERROR:

# A binary has one path whatever it was built with, so what it was linked with is
# written down, and a change of that links it again.
LINKED:=$(BUILD)/linked-with
$(shell mkdir -p $(BUILD); what='$(OBJ) $(LDFLAGS) $(LDLIBS)'; \
	[ "$$(cat $(LINKED) 2>/dev/null)" = "$$what" ] || echo "$$what" >$(LINKED))
$(LINKED): ;

$(OBJ)/%.o: %.c
	@mkdir -p $(@D)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) $(INC) -pthread -MD -MP -c -o $@ $<

$(OBJ)/$(TESTS)/%.o: INC=-I$(TESTS) -Iscripts

# A suite, from the objects its own rule names. The Makefile is what says which
# those are, so a change to it links them again.
$(BUILD)/%_test: Makefile $(LINKED)
	$(Q)$(CC) -pthread -o $@ $(filter %.o,$^) $(LIBS) -lm

# `make` with no target prints the list of targets rather than building.
#
# Over a hundred targets, and the one that used to be first is not the one most
# often wanted: a bare `make` built a binary, which is what `make all` and
# `make sdrprobe` still do, while what a newcomer to this repository needs is
# the name of the suite that covers their change. So the default goal is the
# list.
#
# It is generated rather than written down: `scripts/make_help.py` reads the
# `#:` line above each target, and describes a check with **its own suite's**
# `check_report()` sentence -- the same line the suite prints when it runs.
# A hand-kept list of them is a caption that stops agreeing
# with the picture above it.
.DEFAULT_GOAL := help

#: [Build] every target, and what it is for -- what a bare `make` prints
help:
	$(Q)python3 scripts/make_help.py $(firstword $(MAKEFILE_LIST))

#: [Build] build ./sdrprobe
all: sdrprobe

LTE_SIB1_SRC=$(SRC)/tech/lte_sib1.c $(SRC)/tech/lte_control.c \
	$(SRC)/tech/lte_transport.c $(SRC)/tech/lte_turbo.c $(SRC)/tech/lte_dsp.c

# What is read out of LTE's system information, without the samples.
LTE_SI_SRC=$(SRC)/tech/lte_sib1_message.c $(SRC)/tech/lte_si_message.c \
	$(SRC)/tech/si_schedule.c

# A WiFi frame, from samples to what it says.
WIFI_SRC=$(SRC)/tech/wifi_stream.c $(SRC)/tech/wifi_ofdm.c \
	$(SRC)/tech/wifi_dsss.c $(SRC)/tech/wifi_frame.c \
	$(SRC)/tech/wifi_session.c $(SRC)/tech/wifi_scan_session.c \
	$(SRC)/tech/wifi_pcap.c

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
# files, at the cost of this -I on the one file that reads it. That file has to
# wait for the page the first time; after that its own dependencies say so.
$(OBJ)/$(SRC)/server/viewer_link.o: INC=-I$(BUILD)
$(OBJ)/$(SRC)/server/viewer_link.o: | $(BUILD)/viewer_page.h

# Viewport sizes check-web-layout measures the browser page at: an ordinary
# one, and a short one, which is where a view runs out of room -- Calibration
# lost its last controls at 600 pixels and only the ordinary size was looked
# at. Pass a comma-separated list to sweep more.
WEB_SIZES?=1400x900,1024x600

$(BUILD)/viewer_page.h: scripts/embed_web.py $(WEB_SRC)
	@mkdir -p $(BUILD)
	$(Q)printf '  gen %s\n' $@
	$(Q)python3 scripts/embed_web.py $(WEB_HTML) $@

#: [Build] build ./sdrprobe: the browser Viewer and headless (needs librtlsdr)
sdrprobe: $(call objects,$(SRC)/app/app_main.c $(CORE_SRC) $(DSP_SRC)) Makefile \
		$(LINKED)
	$(Q)printf '  ld  %s\n' $@
	$(Q)$(CC) -pthread -o $@ $(filter %.o,$^) $(LDFLAGS) $(LDLIBS)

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
check-receiver-runtime: $(BUILD)/receiver_runtime_test
	$(Q)./$<
$(BUILD)/receiver_runtime_test: \
		$(call objects,$(TESTS)/receiver_runtime_test.c $(TESTS)/fake_backend.c \
		$(SRC)/runtime/receiver_runtime.c)

# The per-block dispatch, with every callee faked -- see the file comment.
# When each stream is due, over the stream table: no sockets, no view models.
check-viewer-session: $(BUILD)/viewer_session_test
	$(Q)./$<
$(BUILD)/viewer_session_test: $(call objects,$(TESTS)/viewer_session_test.c)

check-loop-watch: $(BUILD)/loop_watch_test
	$(Q)./$<
$(BUILD)/loop_watch_test: $(call objects,$(TESTS)/loop_watch_test.c)

# The loop under every scripted run, over a made-up source.
check-block-loop: $(BUILD)/block_loop_test
	$(Q)./$<
$(BUILD)/block_loop_test: $(call objects,$(TESTS)/block_loop_test.c \
		$(SRC)/runtime/block_loop.c)

# Every scripted run, whole, over a receiver that fails or refuses: what each
# reports and what it exits with. It links the program but its server.
check-scripted-runs: $(BUILD)/scripted_runs_test
	$(Q)./$<
$(BUILD)/scripted_runs_test: $(call objects,$(TESTS)/scripted_runs_test.c \
		$(TESTS)/fake_backend.c $(filter-out $(SRC)/server/%,$(CORE_SRC)) \
		$(DSP_SRC))
$(BUILD)/scripted_runs_test: LIBS=$(LDFLAGS) $(LDLIBS)

check-frame-advance: $(BUILD)/frame_advance_test
	$(Q)./$<
$(BUILD)/frame_advance_test: $(call objects,$(TESTS)/frame_advance_test.c \
		$(SRC)/runtime/frame_advance.c $(SRC)/runtime/decode_view.c \
		$(SRC)/runtime/fm_runtime.c $(SRC)/tech/fm_session.c \
		$(SRC)/tech/fm_scan_session.c $(SRC)/tech/fm_dsp.c $(SRC)/tech/rds.c \
		$(SRC)/core/sdr_dsp.c $(SRC)/runtime/debug_log.c)

# The Scope's view model, built from known inputs -- see the file comment
# in scope_view_model.h for what stays view-owned and why.
check-scope-view-model: $(BUILD)/scope_view_model_test
	$(Q)./$<
$(BUILD)/scope_view_model_test: \
		$(call objects,$(TESTS)/scope_view_model_test.c $(SRC)/runtime/scope_view_model.c \
		$(SRC)/runtime/scope_charts.c $(SRC)/core/sdr_dsp.c \
		$(SRC)/runtime/receiver_view_model.c)

# The shell's half of what a Viewer is told -- the screen's name and the
# applied tuning -- which was six fields on the Scope's chart model until
# `.scratch/layer-boundaries/issues/03-*` item 4. No sample block and no
# scatter history: two plain structs in, one out, and `-lm` alone.
check-receiver-view-model: $(BUILD)/receiver_view_model_test
	$(Q)./$<
$(BUILD)/receiver_view_model_test: \
		$(call objects,$(TESTS)/receiver_view_model_test.c \
		$(SRC)/runtime/receiver_view_model.c)

# The GPS tab, from the sentences to the lines and the charts, with no GPS.
check-gps-view: $(BUILD)/gps_view_test
	$(Q)./$<
$(BUILD)/gps_view_test: $(call objects,$(TESTS)/gps_view_test.c \
		$(TESTS)/fake_backend.c $(SRC)/runtime/gps_runtime.c \
		$(SRC)/runtime/gps_view_model.c)

# The survey's candidate view model, built from known inputs -- see the file
# comment in survey_view_model.h for the two drawings' duplicated decision it
# replaces.
check-survey-view-model: $(BUILD)/survey_view_model_test
	$(Q)./$<
$(BUILD)/survey_view_model_test: \
		$(call objects,$(TESTS)/survey_view_model_test.c \
		$(SRC)/runtime/survey_view_model.c $(SRC)/runtime/survey_session.c \
		$(SRC)/runtime/site_history.c $(SRC)/core/band_plan.c \
		$(SRC)/core/signal_probe.c $(SRC)/core/sdr_dsp.c)

# The FM view's model, built from known inputs -- most of it the funnel's
# closing sentence, which is the one thing in that view a drawing used to
# decide for itself (ADR-0012).
# What the GSM screen says -- four SCH sentences and three BCCH ones, chosen
# inside `DrawText` calls until `web-visualization/07`. Two plain structs in,
# so `-lm` alone; no `struct app`.
#: [Checks] Calibration's source, gate clause and references
check-calibration-view-model: $(BUILD)/calibration_view_model_test
	$(Q)./$<
$(BUILD)/calibration_view_model_test: \
		$(call objects,$(TESTS)/calibration_view_model_test.c \
		$(SRC)/runtime/calibration_view_model.c)

#: [Checks] the Settings panel's staged set against what is applied
check-settings-view-model: $(BUILD)/settings_view_model_test
	$(Q)./$<
$(BUILD)/settings_view_model_test: \
		$(call objects,$(TESTS)/settings_view_model_test.c \
		$(SRC)/runtime/settings_view_model.c $(SRC)/core/sdr_dsp.c)

# Pressing Apply, from the staged set to the configuration on disk, over a
# fake receiver and in a configuration directory of its own.
#: [Checks] applying Settings: what is measured is saved and what is typed is not
check-settings-apply: $(BUILD)/settings_apply_test
	$(Q)./$<
$(BUILD)/settings_apply_test: $(call objects,$(TESTS)/settings_apply_test.c \
		$(TESTS)/fake_backend.c $(SRC)/runtime/settings_runtime.c \
		$(SRC)/runtime/calibration_apply.c $(SRC)/runtime/drift_check.c \
		$(SRC)/runtime/receiver_borrow.c $(SRC)/runtime/receiver_runtime.c \
		$(SRC)/runtime/installation.c $(SRC)/runtime/config.c \
		$(SRC)/runtime/site_history.c $(SRC)/runtime/options.c \
		$(SRC)/runtime/debug_log.c $(SRC)/core/signal_frame.c \
		$(SRC)/core/sdr_dsp.c $(SRC)/tech/gsm_dsp.c)

#: [Checks] the LTE screen's cell, statistics, broadcast and findings
check-lte-view-model: $(BUILD)/lte_view_model_test
	$(Q)./$<
$(BUILD)/lte_view_model_test: $(call objects,$(TESTS)/lte_view_model_test.c \
		$(SRC)/runtime/lte_view_model.c $(SRC)/tech/lte_mib.c \
		$(SRC)/tech/lte_sib1_session.c $(LTE_SI_SRC) $(LTE_SIB1_SRC))

#: [Checks] the 5G screen's scan, cells and operators
check-nr-view-model: $(BUILD)/nr_view_model_test
	$(Q)./$<
$(BUILD)/nr_view_model_test: $(call objects,$(TESTS)/nr_view_model_test.c \
		$(SRC)/runtime/nr_view_model.c $(SRC)/tech/si_schedule.c)

#: [Checks] the SRD screen's tuning, counters and frame log, without a screen
check-srd-view-model: $(BUILD)/srd_view_model_test
	$(Q)./$<
$(BUILD)/srd_view_model_test: $(call objects,$(TESTS)/srd_view_model_test.c \
		$(SRC)/runtime/srd_view_model.c $(SRC)/tech/srd_frame.c \
		$(SRC)/tech/srd_dsp.c $(SRC)/core/sdr_dsp.c $(SRC)/core/signal_probe.c)

#: [Checks] the TETRA screen's identity, funnel and log, without a screen
check-tetra-view-model: $(BUILD)/tetra_view_model_test
	$(Q)./$<
$(BUILD)/tetra_view_model_test: \
		$(call objects,$(TESTS)/tetra_view_model_test.c \
		$(SRC)/runtime/tetra_view_model.c)

#: [Checks] the ADS-B screen's log and funnel, decided without a screen
check-adsb-view-model: $(BUILD)/adsb_view_model_test
	$(Q)./$<
$(BUILD)/adsb_view_model_test: \
		$(call objects,$(TESTS)/adsb_view_model_test.c $(SRC)/runtime/adsb_view_model.c)

#: [Checks] the GSM screen's readouts, decided without a screen
check-gsm-view-model: $(BUILD)/gsm_view_model_test
	$(Q)./$<
$(BUILD)/gsm_view_model_test: $(call objects,$(TESTS)/gsm_view_model_test.c \
		$(SRC)/runtime/gsm_view_model.c $(SRC)/tech/gsm_bcch.c)

check-fm-view-model: $(BUILD)/fm_view_model_test
	$(Q)./$<
$(BUILD)/fm_view_model_test: $(call objects,$(TESTS)/fm_view_model_test.c \
		$(SRC)/runtime/fm_view_model.c $(SRC)/tech/fm_dsp.c $(SRC)/tech/rds.c \
		$(SRC)/core/sdr_dsp.c)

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

check-websocket: $(BUILD)/websocket_test
	$(Q)./$<
$(BUILD)/websocket_test: $(call objects,$(TESTS)/websocket_test.c \
		$(SRC)/server/websocket.c)

check-json-writer: $(BUILD)/json_writer_test
	$(Q)./$<
$(BUILD)/json_writer_test: $(call objects,$(TESTS)/json_writer_test.c \
		$(SRC)/server/json_writer.c)

check-viewer-message: $(BUILD)/viewer_message_test
	$(Q)./$<
$(BUILD)/viewer_message_test: $(call objects,$(TESTS)/viewer_message_test.c \
		$(SRC)/server/viewer_message.c $(SRC)/server/json_writer.c \
		$(SRC)/tech/wifi_frame.c)

# The Viewer link over real loopback sockets -- no receiver, no hardware.
check-viewer-link: $(BUILD)/viewer_link_test
	$(Q)./$<
$(BUILD)/viewer_link_test: $(call objects,$(TESTS)/viewer_link_test.c \
		$(SRC)/server/viewer_link.c $(SRC)/server/viewer_message.c \
		$(SRC)/server/json_writer.c $(SRC)/server/websocket.c \
		$(SRC)/runtime/scope_view_model.c $(SRC)/runtime/receiver_view_model.c \
		$(SRC)/runtime/debug_log.c $(SRC)/server/viewer_command.c)

# The percentage arithmetic behind the Health panel's server-CPU reading,
# against synthetic (wall, cpu) samples -- no process, no socket.
check-process-cpu: $(BUILD)/process_cpu_test
	$(Q)./$<
$(BUILD)/process_cpu_test: $(call objects,$(TESTS)/process_cpu_test.c \
		$(SRC)/server/process_cpu.c)

# The Viewer command line parser (ticket 06), alone: no socket, no
# struct app, no receiver -- what it accepts and, deliberately more of
# what it rejects.
check-viewer-command: $(BUILD)/viewer_command_test
	$(Q)./$<
$(BUILD)/viewer_command_test: $(call objects,$(TESTS)/viewer_command_test.c \
		$(SRC)/server/viewer_command.c)

check-signal-frame: $(BUILD)/signal_frame_test
	$(Q)./$<
$(BUILD)/signal_frame_test: $(call objects,$(TESTS)/signal_frame_test.c \
		$(SRC)/core/signal_frame.c $(SRC)/core/sdr_dsp.c)

check-sdr-dsp: $(BUILD)/sdr_dsp_test
	$(Q)./$<
$(BUILD)/sdr_dsp_test: $(call objects,$(TESTS)/sdr_dsp_test.c \
		$(SRC)/core/sdr_dsp.c)

check-gsm-dsp: $(BUILD)/gsm_dsp_test
	$(Q)./$<
$(BUILD)/gsm_dsp_test: $(call objects,$(TESTS)/gsm_dsp_test.c \
		$(SRC)/tech/gsm_dsp.c $(SRC)/core/sdr_dsp.c)

# The band plan is a table, not DSP: its own check, and the only one here that
# links nothing at all.
# FM broadcast: the discriminator and the 19 kHz pilot every other rate in the
# multiplex is derived from. Probe side, links libm only.
# RDS: the block code, the search that finds group boundaries without a
# preamble, and what a station says about itself. Decoder side; links fm_dsp
# only to reach the real capture.
check-rds: $(BUILD)/rds_test
	$(Q)./$<
$(BUILD)/rds_test: $(call objects,$(TESTS)/rds_test.c $(SRC)/tech/rds.c \
		$(SRC)/tech/fm_dsp.c)

# Band II's scan: the 100 kHz raster, that the coarse sweep covers the band
# with no gap, and what the two passes cost.
check-fm-scan: $(BUILD)/fm_scan_test
	$(Q)./$<
$(BUILD)/fm_scan_test: $(call objects,$(TESTS)/fm_scan_test.c)

# And its sequence, pass by pass, over the same rules.
check-fm-scan-session: $(BUILD)/fm_scan_session_test
	$(Q)./$<
$(BUILD)/fm_scan_session_test: \
		$(call objects,$(TESTS)/fm_scan_session_test.c $(SRC)/tech/fm_scan_session.c \
		$(SRC)/core/sdr_dsp.c)

check-fm-dsp: $(BUILD)/fm_dsp_test
	$(Q)./$<
$(BUILD)/fm_dsp_test: $(call objects,$(TESTS)/fm_dsp_test.c \
		$(SRC)/tech/fm_dsp.c)

# Which allocations the survey offers to sweep, what range each means, and
# the dwell that comes with it. Reads the band plan, links no receiver.
check-survey-bands: $(BUILD)/survey_bands_test
	$(Q)./$<
$(BUILD)/survey_bands_test: $(call objects,$(TESTS)/survey_bands_test.c \
		$(SRC)/core/band_plan.c)

check-band-plan: $(BUILD)/band_plan_test
	$(Q)./$<
$(BUILD)/band_plan_test: $(call objects,$(TESTS)/band_plan_test.c \
		$(SRC)/core/band_plan.c)

check-adsb-dsp: $(BUILD)/adsb_dsp_test
	$(Q)./$<
$(BUILD)/adsb_dsp_test: $(call objects,$(TESTS)/adsb_dsp_test.c \
		$(SRC)/tech/adsb_dsp.c)

# The LTE cell search: the channel map, the three sequences the standard
# fixes, and a whole frame synthesised here and read back. The frame is what
# makes it worth running -- every mapping the plugin uses is written out a
# second time and independently, so agreement means something.
check-lte-dsp: $(BUILD)/lte_dsp_test
	$(Q)./$<
$(BUILD)/lte_dsp_test: $(call objects,$(TESTS)/lte_dsp_test.c \
		$(SRC)/tech/lte_dsp.c $(SRC)/tech/lte_mib.c)

# And the Decoder side of LTE: 480 soft bits to a Master Information Block.
# Scrambling, rate matching, a tail-biting trellis and a masked parity, each
# pushed on in both directions. No samples, no receiver.
check-lte-mib: $(BUILD)/lte_mib_test
	$(Q)./$<
$(BUILD)/lte_mib_test: $(call objects,$(TESTS)/lte_mib_test.c \
		$(SRC)/tech/lte_mib.c)

# The LTE band scan's order: every channel of a band named exactly once, and
# the likely carrier centres named first. Links lte_dsp.c for the band table.
check-lte-scan: $(BUILD)/lte_scan_test
	$(Q)./$<
$(BUILD)/lte_scan_test: $(call objects,$(TESTS)/lte_scan_test.c \
		$(SRC)/tech/lte_dsp.c)

# And its sequence, pass by pass, over the same rules.
check-lte-scan-session: $(BUILD)/lte_scan_session_test
	$(Q)./$<
$(BUILD)/lte_scan_session_test: \
		$(call objects,$(TESTS)/lte_scan_session_test.c $(SRC)/tech/lte_scan_session.c \
		$(SRC)/tech/lte_sib1_session.c $(SRC)/tech/si_schedule.c)

check-wifi-ofdm: $(BUILD)/wifi_ofdm_test
	$(Q)./$<
$(BUILD)/wifi_ofdm_test: $(call objects,$(TESTS)/wifi_ofdm_test.c \
		$(SRC)/tech/wifi_ofdm.c)

check-wifi-dsss: $(BUILD)/wifi_dsss_test
	$(Q)./$<
$(BUILD)/wifi_dsss_test: $(call objects,$(TESTS)/wifi_dsss_test.c \
		$(SRC)/tech/wifi_dsss.c)

check-wifi-frame: $(BUILD)/wifi_frame_test
	$(Q)./$<
$(BUILD)/wifi_frame_test: $(call objects,$(TESTS)/wifi_frame_test.c \
		$(SRC)/tech/wifi_frame.c)

check-wifi-stream: $(BUILD)/wifi_stream_test
	$(Q)./$<
$(BUILD)/wifi_stream_test: $(call objects,$(TESTS)/wifi_stream_test.c \
		$(WIFI_SRC))

check-wifi-session: $(BUILD)/wifi_session_test
	$(Q)./$<
$(BUILD)/wifi_session_test: $(call objects,$(TESTS)/wifi_session_test.c \
		$(WIFI_SRC))

check-wifi-listen: $(BUILD)/wifi_listen_test
	$(Q)./$<
$(BUILD)/wifi_listen_test: $(call objects,$(TESTS)/wifi_listen_test.c \
		$(SRC)/runtime/wifi_listen.c $(WIFI_SRC) $(SRC)/core/iq_ring.c \
		$(SRC)/core/sdr_dsp.c)

check-wifi-scan-session: $(BUILD)/wifi_scan_session_test
	$(Q)./$<
$(BUILD)/wifi_scan_session_test: \
		$(call objects,$(TESTS)/wifi_scan_session_test.c $(SRC)/tech/wifi_scan_session.c)


check-wifi-pcap: $(BUILD)/wifi_pcap_test
	$(Q)./$<
$(BUILD)/wifi_pcap_test: $(call objects,$(TESTS)/wifi_pcap_test.c \
		$(WIFI_SRC))

check-wifi-view-model: $(BUILD)/wifi_view_model_test
	$(Q)./$<
$(BUILD)/wifi_view_model_test: \
		$(call objects,$(TESTS)/wifi_view_model_test.c $(SRC)/runtime/wifi_view_model.c \
		$(WIFI_SRC))

check-wifi-view: $(BUILD)/wifi_view_test
	$(Q)./$<
$(BUILD)/wifi_view_test: $(call objects,$(TESTS)/wifi_view_test.c \
		$(SRC)/runtime/wifi_runtime.c $(SRC)/runtime/wifi_listen.c \
		$(SRC)/runtime/receiver_borrow.c $(WIFI_SRC) $(SRC)/core/iq_ring.c \
		$(SRC)/core/sdr_dsp.c)

check-nr-dsp: $(BUILD)/nr_dsp_test
	$(Q)./$<
$(BUILD)/nr_dsp_test: $(call objects,$(TESTS)/nr_dsp_test.c \
		$(SRC)/tech/nr_dsp.c $(SRC)/tech/nr_mib.c $(SRC)/tech/nr_polar.c \
		$(SRC)/tech/lte_dsp.c)

check-nr-mib: $(BUILD)/nr_mib_test
	$(Q)./$<
$(BUILD)/nr_mib_test: $(call objects,$(TESTS)/nr_mib_test.c \
		$(SRC)/tech/nr_mib.c $(SRC)/tech/nr_polar.c)

check-nr-control: $(BUILD)/nr_control_test
	$(Q)./$<
$(BUILD)/nr_control_test: $(call objects,$(TESTS)/nr_control_test.c \
		$(SRC)/tech/nr_control.c $(SRC)/tech/nr_polar.c)

check-nr-shared: $(BUILD)/nr_shared_test
	$(Q)./$<
$(BUILD)/nr_shared_test: $(call objects,$(TESTS)/nr_shared_test.c \
		$(SRC)/tech/nr_shared.c $(SRC)/tech/nr_ldpc.c)

check-nr-sib1-message: $(BUILD)/nr_sib1_message_test
	$(Q)./$<
$(BUILD)/nr_sib1_message_test: \
		$(call objects,$(TESTS)/nr_sib1_message_test.c $(SRC)/tech/nr_sib1_message.c)

NR_SIB1_SRC=$(SRC)/tech/nr_sib1.c $(SRC)/tech/nr_control.c \
	$(SRC)/tech/nr_shared.c $(SRC)/tech/nr_ldpc.c $(SRC)/tech/nr_sib1_message.c \
	$(SRC)/tech/nr_dsp.c $(SRC)/tech/nr_mib.c $(SRC)/tech/nr_polar.c \
	$(SRC)/tech/lte_dsp.c $(SRC)/core/sdr_dsp.c

check-nr-sib1: $(BUILD)/nr_sib1_test
	$(Q)./$<
$(BUILD)/nr_sib1_test: $(call objects,$(TESTS)/nr_sib1_test.c \
		$(NR_SIB1_SRC))

check-nr-whose: $(BUILD)/nr_whose_test
	$(Q)./$<
$(BUILD)/nr_whose_test: $(call objects,$(TESTS)/nr_whose_test.c \
		$(SRC)/tech/nr_whose.c $(NR_SIB1_SRC))

check-nr-view: $(BUILD)/nr_view_test
	$(Q)./$<
$(BUILD)/nr_view_test: $(call objects,$(TESTS)/nr_view_test.c \
		$(SRC)/runtime/nr_runtime.c $(SRC)/runtime/receiver_borrow.c \
		$(SRC)/tech/nr_whose.c $(SRC)/tech/nr_scan_session.c $(SRC)/core/iq_ring.c \
		$(SRC)/core/sdr_dsp.c)

check-nr-scan-session: $(BUILD)/nr_scan_session_test
	$(Q)./$<
$(BUILD)/nr_scan_session_test: \
		$(call objects,$(TESTS)/nr_scan_session_test.c $(SRC)/tech/nr_scan_session.c)

check-nr-scan: $(BUILD)/nr_scan_test
	$(Q)./$<
$(BUILD)/nr_scan_test: $(call objects,$(TESTS)/nr_scan_test.c)

# Command-line parsing: every flag, every rejection. Pure text in, options
# out, so it links nothing at all.
# The antenna and site that persist between runs. Mostly text in, text out --
# and one test that writes files, because ADR-0022's amended promise is that a
# legacy site-only history is never opened, which nothing pure can assert. It
# runs in a temporary directory of its own and never touches surveys/.
check-installation: $(BUILD)/installation_test
	$(Q)./$<
$(BUILD)/installation_test: $(call objects,$(TESTS)/installation_test.c \
		$(SRC)/runtime/installation.c $(SRC)/runtime/config.c \
		$(SRC)/runtime/site_history.c $(SRC)/runtime/debug_log.c)

check-config: $(BUILD)/config_test
	$(Q)./$<
$(BUILD)/config_test: $(call objects,$(TESTS)/config_test.c \
		$(SRC)/runtime/config.c $(SRC)/runtime/debug_log.c)

# Naming a saved sweep, and escaping what goes in it. The write itself needs a
# receiver and a directory; these two do not, and they are where it goes wrong.
check-survey-record: $(BUILD)/survey_record_test
	$(Q)./$<
$(BUILD)/survey_record_test: $(call objects,$(TESTS)/survey_record_test.c \
		$(SRC)/runtime/survey_record.c $(SRC)/core/band_plan.c \
		$(SRC)/core/sdr_dsp.c)

check-survey-store: $(BUILD)/survey_store_test
	$(Q)./$<
$(BUILD)/survey_store_test: $(call objects,$(TESTS)/survey_store_test.c \
		$(SRC)/runtime/survey_store.c $(SRC)/runtime/survey_record.c \
		$(SRC)/core/sdr_dsp.c $(SRC)/core/band_plan.c)

# One LTE chain walk, over both external captures. No window, no receiver.
check-lte-chain-analysis: $(BUILD)/lte_chain_analysis_test
	$(Q)./$<
$(BUILD)/lte_chain_analysis_test: \
		$(call objects,$(TESTS)/lte_chain_analysis_test.c \
		$(SRC)/tech/lte_chain_analysis.c $(SRC)/tech/lte_session.c \
		$(SRC)/tech/lte_measure.c $(SRC)/tech/lte_hold.c $(SRC)/tech/lte_remove.c \
		$(SRC)/tech/lte_dsp.c $(SRC)/tech/lte_mib.c $(SRC)/core/sdr_dsp.c)

# A clock family in octaves rather than harmonics: f, 2f, 4f and never 3f.
check-clock-chain: $(BUILD)/clock_chain_test
	$(Q)./$<
$(BUILD)/clock_chain_test: $(call objects,$(TESTS)/clock_chain_test.c)

# Whose oscillator a reading belongs to: three numbers, no receiver.
check-reading-origin: $(BUILD)/reading_origin_test
	$(Q)./$<
$(BUILD)/reading_origin_test: $(call objects,$(TESTS)/reading_origin_test.c)

# What a site has heard before, and how a sweep is judged against it.
check-site-history: $(BUILD)/site_history_test
	$(Q)./$<
$(BUILD)/site_history_test: $(call objects,$(TESTS)/site_history_test.c \
		$(SRC)/runtime/site_history.c)

# Asking again about what a sweep called new or missing.
check-survey-confirm: $(BUILD)/survey_confirm_test
	$(Q)./$<
$(BUILD)/survey_confirm_test: $(call objects,$(TESTS)/survey_confirm_test.c)

# Local maxima to signals: one carrier has several, and reporting each is how
# one station becomes five things to remember.
check-survey-carrier: $(BUILD)/survey_carrier_test
	$(Q)./$<
$(BUILD)/survey_carrier_test: $(call objects,$(TESTS)/survey_carrier_test.c)

check-options: $(BUILD)/options_test
	$(Q)./$<
$(BUILD)/options_test: $(call objects,$(TESTS)/options_test.c \
		$(SRC)/runtime/options.c)

# Whole paths through the built program, over the captures in testfiles/:
# decode, record, and the flags that reach them. Needs the binary; needs no
# receiver and nobody watching. A group of captures is a suite of its own, so
# that five run side by side: 24 s in a row, 7 s for the longest.
PIPELINES=check-pipelines-cells check-pipelines-gsm check-pipelines-remote \
	check-pipelines-others check-pipelines-container
#: [Gate] the built program over testfiles/, asserting on stdout (five groups)
check-pipelines: $(PIPELINES)
$(PIPELINES): check-pipelines-%: sdrprobe $(TESTS)/pipelines.sh $(FORMAT16)
	@$(TESTS)/pipelines.sh $*

# When a frequency correction may be trusted (ADR-0004). Pure arithmetic, so
# the rule can be checked clause by clause without a receiver.
check-calibration: $(BUILD)/calibration_gate_test
	$(Q)./$<
$(BUILD)/calibration_gate_test: \
		$(call objects,$(TESTS)/calibration_gate_test.c)

#: [Checks] calibrating on the GPS's pulse, and losing the fix or the pulse
check-gps-calibration: $(BUILD)/gps_calibration_test
	$(Q)./$<
$(BUILD)/gps_calibration_test: \
		$(call objects,$(TESTS)/gps_calibration_test.c $(TESTS)/fake_backend.c \
		$(SRC)/runtime/gps_calibration.c $(SRC)/runtime/calibration_apply.c \
		$(SRC)/runtime/installation.c $(SRC)/runtime/config.c \
		$(SRC)/runtime/site_history.c $(SRC)/runtime/options.c \
		$(SRC)/runtime/debug_log.c)

# The debug log: off unless asked for, and one flushed line per event.
check-debug-log: $(BUILD)/debug_log_test
	$(Q)./$<
$(BUILD)/debug_log_test: $(call objects,$(TESTS)/debug_log_test.c \
		$(SRC)/runtime/debug_log.c)

# The BCCH: four bursts to a System Information message. The Decoder context's
# side of GSM -- interleaving, the Fire code, the convolutional code, and what
# the message says. No samples, no receiver.
check-gsm-bcch: $(BUILD)/gsm_bcch_test
	$(Q)./$<
$(BUILD)/gsm_bcch_test: $(call objects,$(TESTS)/gsm_bcch_test.c \
		$(SRC)/tech/gsm_bcch.c)

# Whether consecutive SCH decodes hang together: the hyperframe wrap, the
# elapsed time a frame number is judged against, and a BSIC that changes.
check-fm-session: $(BUILD)/fm_session_test
	$(Q)./$<
$(BUILD)/fm_session_test: $(call objects,$(TESTS)/fm_session_test.c \
		$(SRC)/tech/fm_session.c $(SRC)/tech/fm_dsp.c $(SRC)/tech/rds.c \
		$(SRC)/core/sdr_dsp.c)

check-adsb-session: $(BUILD)/adsb_session_test
	$(Q)./$<
$(BUILD)/adsb_session_test: $(call objects,$(TESTS)/adsb_session_test.c \
		$(SRC)/tech/adsb_session.c $(SRC)/tech/adsb_dsp.c $(SRC)/core/sdr_dsp.c)

check-lte-session: $(BUILD)/lte_session_test
	$(Q)./$<
$(BUILD)/lte_session_test: $(call objects,$(TESTS)/lte_session_test.c \
		$(SRC)/tech/lte_session.c $(SRC)/tech/lte_measure.c $(SRC)/tech/lte_hold.c \
		$(SRC)/tech/lte_remove.c $(SRC)/tech/lte_dsp.c $(SRC)/tech/lte_mib.c \
		$(SRC)/core/sdr_dsp.c)

check-tetra-session: $(BUILD)/tetra_session_test
	$(Q)./$<
$(BUILD)/tetra_session_test: $(call objects,$(TESTS)/tetra_session_test.c \
		$(SRC)/tech/tetra_session.c $(SRC)/tech/tetra_dsp.c \
		$(SRC)/tech/tetra_sync.c $(SRC)/core/sdr_dsp.c $(SRC)/core/signal_probe.c)

check-gsm-session: $(BUILD)/gsm_session_test
	$(Q)./$<
$(BUILD)/gsm_session_test: $(call objects,$(TESTS)/gsm_session_test.c \
		$(SRC)/tech/gsm_session.c $(SRC)/tech/gsm_dsp.c $(SRC)/tech/gsm_bcch.c \
		$(SRC)/core/sdr_dsp.c)

check-gsm-continuity: $(BUILD)/gsm_continuity_test
	$(Q)./$<
$(BUILD)/gsm_continuity_test: $(call objects,$(TESTS)/gsm_continuity_test.c)

# What the ADS-B view decides: whether Mode S could be there, which frame the
# analysis charts describe, the message log, and the funnel counters.
check-adsb-analysis: $(BUILD)/adsb_analysis_test
	$(Q)./$<
$(BUILD)/adsb_analysis_test: $(call objects,$(TESTS)/adsb_analysis_test.c)

# The GSM 900 band scan: how the downlink is covered, and which channel the
# operator is handed at the end. That single ARFCN is the scan's whole output.
check-scan: $(BUILD)/scan_plan_test
	$(Q)./$<
$(BUILD)/scan_plan_test: $(call objects,$(TESTS)/scan_plan_test.c)

# The handoff between the acquisition thread and the renderer: the
# overwriteable slot (ADR-0002), the lossless mode scripted playback needs, and
# the file worker driven against a real capture. Links librtlsdr for the device
# type only -- it never opens one.
check-acquisition: $(BUILD)/acquisition_test
	$(Q)./$<
$(BUILD)/acquisition_test: $(call objects,$(TESTS)/acquisition_test.c \
		$(SRC)/runtime/acquisition.c $(SRC)/core/iq_ring.c $(shell pkg-config \
		--libs librtlsdr))

check-iq-ring: $(BUILD)/iq_ring_test
	$(Q)./$<
$(BUILD)/iq_ring_test: $(call objects,$(TESTS)/iq_ring_test.c \
		$(SRC)/core/iq_ring.c)

# Which candidates the survey should warn about: the receiver's own reference
# comb, and the DC offset at each step centre. The check is built from a real
# sweep taken with the antenna disconnected.
check-signal-findings: $(BUILD)/signal_findings_test
	$(Q)./$<
$(BUILD)/signal_findings_test: \
		$(call objects,$(TESTS)/signal_findings_test.c)

check-signal-analysis: $(BUILD)/signal_analysis_test
	$(Q)./$<
$(BUILD)/signal_analysis_test: \
		$(call objects,$(TESTS)/signal_analysis_test.c $(SRC)/runtime/signal_analysis.c \
		$(SRC)/core/signal_probe.c $(SRC)/tech/srd_dsp.c $(SRC)/core/sdr_dsp.c \
		$(SRC)/core/iq_ring.c)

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

$(FORMAT16): $(BUILD)/testfiles16/%.bin: testfiles/%.bin testfiles/%.json \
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

check-device-backend: $(BUILD)/device_backend_test $(FORMAT16)
	$(Q)./$<
$(BUILD)/device_backend_test: $(call objects,$(TESTS)/device_backend_test.c \
		$(SRC)/runtime/backend_capture.c)

check-soapy-backend: $(BUILD)/soapy_backend_test
	$(Q)./$<
$(BUILD)/soapy_backend_test: $(call objects,\
		$(TESTS)/soapy_backend_test.c $(SRC)/runtime/backend_soapy.c)

check-capture-sidecar: $(BUILD)/capture_sidecar_test $(FORMAT16)
	$(Q)./$<
$(BUILD)/capture_sidecar_test: \
		$(call objects,$(TESTS)/capture_sidecar_test.c)

check-probe-capture: $(BUILD)/probe_capture_test
	$(Q)./$<
$(BUILD)/probe_capture_test: $(call objects,\
		$(TESTS)/probe_capture_test.c $(SRC)/core/sdr_dsp.c)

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

check-device-profile: $(BUILD)/device_profile_test
	$(Q)./$<
$(BUILD)/device_profile_test: $(call objects,$(TESTS)/device_profile_test.c)

check-sample-format: $(BUILD)/sample_format_test scripts/rescale_capture.c \
		$(FORMAT16)
	$(Q)./$<
$(BUILD)/sample_format_test: $(call objects,$(TESTS)/sample_format_test.c \
		$(SRC)/core/sdr_dsp.c)

check-signal-probe: $(BUILD)/signal_probe_test
	$(Q)./$<
$(BUILD)/signal_probe_test: $(call objects,$(TESTS)/signal_probe_test.c \
		$(SRC)/core/signal_probe.c)

check-lte-findings: $(BUILD)/lte_findings_test
	$(Q)./$<
$(BUILD)/lte_findings_test: $(call objects,$(TESTS)/lte_findings_test.c)

check-lte-stats: $(BUILD)/lte_stats_test
	$(Q)./$<
$(BUILD)/lte_stats_test: $(call objects,$(TESTS)/lte_stats_test.c)

check-lte-confirm: $(BUILD)/lte_confirm_test
	$(Q)./$<
$(BUILD)/lte_confirm_test: $(call objects,$(TESTS)/lte_confirm_test.c)

check-suspect: $(BUILD)/survey_suspect_test
	$(Q)./$<
$(BUILD)/survey_suspect_test: $(call objects,$(TESTS)/survey_suspect_test.c \
		$(SRC)/core/band_plan.c)

# The sweep itself: the step plan, the fold, and what measuring a candidate
# adds up to. None of it is visible when it is wrong -- a gap between steps
# hides whatever transmits in it and the chart looks right -- so the arithmetic
# is the only place it can be caught.
check-survey-sweep: $(BUILD)/survey_sweep_test
	$(Q)./$<
$(BUILD)/survey_sweep_test: $(call objects,$(TESTS)/survey_sweep_test.c)

# The startup sequence: find a reference, measure the crystal against it, and
# hold the answer at the gate. GSM first because only an FCCH-backed
# calibration enables the drift re-check, and a band of GSM costs seconds
# where a band of LTE costs minutes. The settle here is timed from the tuning
# and not from the request, which is the fault no capture can reach -- nothing
# in testfiles/ retunes (ADR-0012, ADR-0024).
check-startup-session: $(BUILD)/startup_session_test
	$(Q)./$<
$(BUILD)/startup_session_test: $(call objects,$(TESTS)/startup_session_test.c \
		$(SRC)/runtime/startup_session.c $(DSP_SRC))

# And its adapter: what a tuning the receiver refuses leads to.
check-startup-runtime: $(BUILD)/startup_runtime_test
	$(Q)./$<
$(BUILD)/startup_runtime_test: \
		$(call objects,$(TESTS)/startup_runtime_test.c $(SRC)/runtime/startup_runtime.c \
		$(SRC)/runtime/startup_session.c $(SRC)/runtime/receiver_borrow.c \
		$(DSP_SRC))

# And the page's own way into it: Start and Scan GSM, over a made-up band.
PAGE_CAL_SRC=$(SRC)/runtime/calibration_reference.c \
	$(SRC)/runtime/calibration_runtime.c $(SRC)/runtime/calibration_apply.c \
	$(SRC)/runtime/startup_runtime.c $(SRC)/runtime/startup_session.c \
	$(SRC)/runtime/scan_runtime.c $(SRC)/runtime/gsm_runtime.c \
	$(SRC)/runtime/receiver_borrow.c $(SRC)/runtime/installation.c \
	$(SRC)/runtime/config.c $(SRC)/runtime/site_history.c \
	$(SRC)/runtime/options.c $(SRC)/runtime/debug_log.c
check-page-calibration: $(BUILD)/page_calibration_test
	$(Q)./$<
$(BUILD)/page_calibration_test: \
		$(call objects,$(TESTS)/page_calibration_test.c $(PAGE_CAL_SRC) $(DSP_SRC))

# The survey's own state machine: which block is stale, when a step is over,
# what a confirmation pass asks about and concludes, what a watch reports.
# Every one of those used to be reachable only by running the program against
# a dongle and clicking (ADR-0012).
check-survey-session: $(BUILD)/survey_session_test
	$(Q)./$<
$(BUILD)/survey_session_test: $(call objects,$(TESTS)/survey_session_test.c \
		$(SRC)/runtime/survey_session.c $(SRC)/runtime/site_history.c \
		$(SRC)/core/band_plan.c $(SRC)/core/signal_probe.c $(SRC)/core/sdr_dsp.c)

# What the survey's runtime stands on, short of the receiver and the tabs.
HANDOFF_SRC=$(SRC)/runtime/survey_installation.c $(SRC)/runtime/survey_session.c \
	$(SRC)/runtime/survey_view_model.c $(SRC)/runtime/survey_record.c \
	$(SRC)/runtime/survey_store.c $(SRC)/runtime/installation.c \
	$(SRC)/runtime/config.c $(SRC)/runtime/site_history.c \
	$(SRC)/runtime/debug_log.c $(SRC)/runtime/options.c \
	$(SRC)/core/band_plan.c $(SRC)/core/signal_probe.c $(SRC)/core/sdr_dsp.c \
	$(SRC)/tech/gsm_dsp.c $(SRC)/tech/lte_dsp.c

check-survey-installation: $(BUILD)/survey_installation_test
	$(Q)./$<
$(BUILD)/survey_installation_test: \
		$(call objects,$(TESTS)/survey_installation_test.c \
		$(SRC)/runtime/survey_runtime.c $(SRC)/runtime/drift_check.c \
		$(SRC)/runtime/receiver_borrow.c $(SRC)/runtime/calibration_apply.c \
		$(HANDOFF_SRC))

#: [Checks] the decode views' controls as a browser asks for them, and refusals
check-decode-controls: $(BUILD)/decode_controls_test
	$(Q)./$<
$(BUILD)/decode_controls_test: \
		$(call objects,$(TESTS)/decode_controls_test.c $(SRC)/runtime/decode_controls.c \
		$(SRC)/runtime/receiver_view_model.c $(SRC)/tech/lte_sib1_session.c \
		$(LTE_SI_SRC) $(LTE_SIB1_SRC))

#: [Checks] a signal picked off a waterfall, held, saved and reported on
check-signal-pick: $(BUILD)/signal_pick_test
	$(Q)./$<
$(BUILD)/signal_pick_test: $(call objects,$(TESTS)/signal_pick_test.c \
		$(SRC)/runtime/signal_pick.c $(SRC)/runtime/signal_analysis.c \
		$(SRC)/core/signal_probe.c $(SRC)/tech/srd_dsp.c $(SRC)/core/sdr_dsp.c \
		$(SRC)/core/iq_ring.c)

#: [Checks] choosing what to calibrate against, and what it leaves behind
check-calibration-reference: $(BUILD)/calibration_reference_test
	$(Q)./$<
$(BUILD)/calibration_reference_test: \
		$(call objects,$(TESTS)/calibration_reference_test.c \
		$(SRC)/runtime/calibration_reference.c)

#: [Checks] the survey's controls as a browser asks for them, and where a candidate goes next
check-survey-handoff: $(BUILD)/survey_handoff_test
	$(Q)./$<
$(BUILD)/survey_handoff_test: $(call objects,$(TESTS)/survey_handoff_test.c \
		$(SRC)/runtime/survey_handoff.c $(SRC)/runtime/survey_controls.c \
		$(SRC)/runtime/survey_runtime.c $(SRC)/runtime/receiver_borrow.c \
		$(HANDOFF_SRC))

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
# claim.

# Who borrowed the receiver's tuning, and in what order they give it back.
# Nine views each restored their own frequency and no rule connected them, so
# an out-of-order return was expressible and silent. Plain integers here, so
# the ordering is reachable without a receiver (ADR-0012).
check-receiver-lease: $(BUILD)/receiver_lease_test
	$(Q)./$<
$(BUILD)/receiver_lease_test: $(call objects,$(TESTS)/receiver_lease_test.c)

# Longest first, because `make -j` starts them in this order and a long one
# started late adds its tail to the run. Where they stand has to be right for
# the first dozen; the rest fill the gaps. To see the times again:
#
#   for r in $(make -pqs help | grep -oE '^check-[a-z0-9-]+:' | tr -d :); do
#       ( TIMEFORMAT="%R $r"; time make -s $r >/dev/null ); done 2>&1 | sort -rn
CHECK_UNITS=check-web-layout check-nr-view check-lte-session check-wifi-dsss \
	check-lte-remove check-lte-chain-analysis check-lte-mib \
	check-page-calibration check-lte-dsp check-wifi-view \
	check-pipelines-cells check-touched-picks check-pipelines-gsm \
	check-nr-dsp check-pipelines-remote check-startup-session \
	check-wifi-session check-pipelines-others check-nr-shared \
	check-pipelines-container check-fm-dsp check-scripted-runs \
	check-signal-probe check-wifi-ofdm check-wifi-listen check-srd-frame \
	check-srd-dsp check-gsm-dsp check-nr-whose check-gsm-session \
	check-nr-control check-wifi-stream check-lte-sib1 check-nr-sib1 \
	check-signal-analysis check-fm-session check-tetra-dsp \
	check-probe-sources check-survey-session check-survey-installation \
	check-viewer-link check-frame-advance check-srd-session \
	check-signal-pick check-wifi-view-model check-tetra-session check-rds \
	check-gsm-bcch check-sample-format check-layers check-nr-mib \
	check-nr-view-model check-acquisition check-sdr-dsp \
	check-page-contract check-make-help check-no-graphics check-websocket \
	check-lte-control check-lte-turbo check-json-writer check-gps-view \
	check-lte-whose check-adsb-session check-freq-window check-page-data \
	check-fm-scan-session check-iq-ring check-loop-watch \
	check-viewer-message check-installation check-decode-controls \
	check-settings-apply check-add-argument check-gps-calibration \
	check-lte-stats check-process-cpu check-survey-handoff \
	check-lte-view-model check-viewer-session check-startup-runtime \
	check-receiver-runtime check-nr-scan-session check-receiver-view-model \
	check-adsb-dsp check-survey-view-model check-signal-frame \
	check-device-backend check-calibration-reference check-viewer-command \
	check-nr-scan check-scan check-options check-calibration check-suspect \
	check-block-loop check-config check-site-history \
	check-tetra-view-model check-capture-sidecar check-wifi-pcap \
	check-survey-store check-debug-log check-reading-origin \
	check-lte-transport check-lte-sib1-session check-srd-view-model \
	check-calibration-view-model check-clock-chain check-device-profile \
	check-band-plan check-survey-bands check-lte-confirm \
	check-settings-view-model check-lte-sib1-borrow check-gsm-continuity \
	check-fm-view-model check-fm-scan check-survey-sweep \
	check-survey-record check-lte-sib1-message check-lte-findings \
	check-signal-findings check-gsm-view-model check-soapy-backend \
	check-nr-sib1-message check-scope-view-model check-adsb-view-model \
	check-receiver-lease check-survey-carrier check-lte-si-message \
	check-probe-capture check-wifi-frame check-adsb-analysis \
	check-tetra-sync check-wifi-scan-session check-survey-confirm \
	check-srd-record check-lte-scan check-lte-scan-session

TALLY=$(BUILD)/check-tally

# How many suites at once.
#
# The units share the objects, which make builds once each, and nothing else:
# no fixture, no port and no temporary path in common. The two things left are
# handled rather than assumed.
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
# **Half the cores, not all of them, and that is measured.** These suites
# stream large float arrays and saturate memory bandwidth before they run out of
# cores, so past a point another job makes every running job slower:
#
#   -j3  114 s     -j4  105 s     -j6  99 s     -j8  112 s
#
# one gate each on 2027-01-02, on eight cores, everything built. So `nproc` is
# the wrong default and `nproc/2` is about right. Override it if
# a machine says otherwise -- `make CHECK_JOBS=8 check` -- and re-measure
# rather than assuming, because the shape of that curve is a property of the
# memory subsystem and not of this Makefile.
CHECK_JOBS?=$(shell echo $$(( $$(nproc 2>/dev/null || echo 4) / 2 )) )
ifeq ($(CHECK_JOBS),0)
CHECK_JOBS=1
endif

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

check-lte-turbo: $(BUILD)/lte_turbo_test
	$(Q)./$<
$(BUILD)/lte_turbo_test: $(call objects,$(TESTS)/lte_turbo_test.c \
		$(SRC)/tech/lte_turbo.c)

check-tetra-dsp: $(BUILD)/tetra_dsp_test
	$(Q)./$<
$(BUILD)/tetra_dsp_test: $(call objects,$(TESTS)/tetra_dsp_test.c \
		$(SRC)/tech/tetra_dsp.c $(SRC)/core/signal_probe.c)

check-srd-dsp: $(BUILD)/srd_dsp_test
	$(Q)./$<
$(BUILD)/srd_dsp_test: $(call objects,$(TESTS)/srd_dsp_test.c \
		$(SRC)/tech/srd_dsp.c $(SRC)/core/sdr_dsp.c $(SRC)/core/signal_probe.c)

check-srd-frame: $(BUILD)/srd_frame_test
	$(Q)./$<
$(BUILD)/srd_frame_test: $(call objects,$(TESTS)/srd_frame_test.c \
		$(SRC)/tech/srd_frame.c $(SRC)/tech/srd_dsp.c $(SRC)/core/sdr_dsp.c \
		$(SRC)/core/signal_probe.c)

check-srd-record: $(BUILD)/srd_record_test
	$(Q)./$<
$(BUILD)/srd_record_test: $(call objects,$(TESTS)/srd_record_test.c)

check-srd-session: $(BUILD)/srd_session_test
	$(Q)./$<
$(BUILD)/srd_session_test: $(call objects,$(TESTS)/srd_session_test.c \
		$(SRC)/tech/srd_session.c $(SRC)/tech/srd_dsp.c $(SRC)/tech/srd_frame.c \
		$(SRC)/core/sdr_dsp.c $(SRC)/core/signal_probe.c)

check-tetra-sync: $(BUILD)/tetra_sync_test
	$(Q)./$<
$(BUILD)/tetra_sync_test: $(call objects,$(TESTS)/tetra_sync_test.c \
		$(SRC)/tech/tetra_sync.c)

check-lte-transport: $(BUILD)/lte_transport_test
	$(Q)./$<
$(BUILD)/lte_transport_test: $(call objects,$(TESTS)/lte_transport_test.c \
		$(SRC)/tech/lte_transport.c $(SRC)/tech/lte_turbo.c)

check-lte-control: $(BUILD)/lte_control_test
	$(Q)./$<
$(BUILD)/lte_control_test: $(call objects,$(TESTS)/lte_control_test.c \
		$(SRC)/tech/lte_control.c $(SRC)/tech/lte_mib.c $(SRC)/tech/lte_turbo.c)

check-lte-remove: $(BUILD)/lte_remove_test
	$(Q)./$<
$(BUILD)/lte_remove_test: $(call objects,$(TESTS)/lte_remove_test.c \
		$(SRC)/tech/lte_remove.c $(SRC)/tech/lte_session.c \
		$(SRC)/tech/lte_measure.c $(SRC)/tech/lte_hold.c $(SRC)/tech/lte_dsp.c \
		$(SRC)/tech/lte_mib.c $(SRC)/core/sdr_dsp.c)

check-lte-sib1: $(BUILD)/lte_sib1_test
	$(Q)./$<
$(BUILD)/lte_sib1_test: $(call objects,$(TESTS)/lte_sib1_test.c \
		$(LTE_SIB1_SRC))

check-lte-sib1-message: $(BUILD)/lte_sib1_message_test
	$(Q)./$<
$(BUILD)/lte_sib1_message_test: \
		$(call objects,$(TESTS)/lte_sib1_message_test.c $(SRC)/tech/lte_sib1_message.c)

check-lte-si-message: $(BUILD)/lte_si_message_test
	$(Q)./$<
$(BUILD)/lte_si_message_test: $(call objects,$(TESTS)/lte_si_message_test.c \
		$(LTE_SI_SRC))

check-lte-sib1-session: $(BUILD)/lte_sib1_session_test
	$(Q)./$<
$(BUILD)/lte_sib1_session_test: \
		$(call objects,$(TESTS)/lte_sib1_session_test.c $(SRC)/tech/lte_sib1_session.c \
		$(SRC)/tech/si_schedule.c)

check-lte-sib1-borrow: $(BUILD)/lte_sib1_borrow_test
	$(Q)./$<
$(BUILD)/lte_sib1_borrow_test: \
		$(call objects,$(TESTS)/lte_sib1_borrow_test.c $(SRC)/runtime/lte_sib1_runtime.c \
		$(SRC)/runtime/receiver_borrow.c $(SRC)/tech/lte_sib1_session.c \
		$(SRC)/tech/si_schedule.c)

check-lte-whose: $(BUILD)/lte_whose_test
	$(Q)./$<
$(BUILD)/lte_whose_test: $(call objects,$(TESTS)/lte_whose_test.c \
		$(SRC)/tech/lte_scan_session.c $(SRC)/runtime/lte_runtime.c \
		$(SRC)/runtime/lte_sib1_runtime.c $(SRC)/runtime/receiver_borrow.c \
		$(SRC)/tech/lte_sib1_session.c $(SRC)/tech/si_schedule.c)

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
		 $(SRC)/tech/lte_mib.c $(SRC)/tech/lte_mib.h \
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
probe-nr: scripts/nr_probe.c $(PROBE_HDR) \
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
probe-wifi: scripts/wifi_probe.c $(PROBE_HDR) $(WIFI_SRC) \
		$(SRC)/core/sdr_dsp.c
	@mkdir -p $(BUILD)
	$(Q)$(CC) $(CFLAGS) $(SRC_INC) -o $(BUILD)/wifi_probe \
		scripts/wifi_probe.c $(WIFI_SRC) $(SRC)/core/sdr_dsp.c -lm
	$(Q)./$(BUILD)/wifi_probe $(FILE_WIFI) $(SHOW_WIFI)

#: whose 5G cell it is, by SIB1, look by look, at 30.72 MS/s (FILE_NR= FREQ_NR= SHOW_SIB1=identity)
probe-nr-sib1: scripts/nr_sib1_probe.c $(PROBE_HDR) $(NR_SIB1_SRC)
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
bench-dsp: scripts/dsp_bench.c $(PROBE_HDR) $(DSP_SRC)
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

.PHONY: help all check check-make-help $(CHECK_UNITS) check-pipelines hooks check-dsp probe-gsm-chain probe-adsb-chain probe-lte-chain probe-nbiot probe-two-cell probe-signal probe-ook probe-fcch probe-tone probe-artifacts probe-periodicity probe-nr probe-wifi probe-survey-threshold bench-dsp screens rescale-capture add-argument clean

-include $(shell find $(OBJ) -name '*.d' 2>/dev/null)
