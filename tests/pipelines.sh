#!/bin/sh
# Whole paths through the assembled program, driven from the command line and
# asserted on stdout. No hardware, no person: the captures in
# testfiles/ stand in for the receiver (ADR-0012, layer 2).
#
# Unit checks prove the pieces; this proves they are wired together. A change
# that leaves every unit check passing while breaking the decode path, the
# recording path, or the flags that reach them fails here instead of on
# someone's desk.
#
# A missing external capture skips its group and is reported in the summary.
#
#     make check-pipelines
#
set -u

root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root" || exit 2
probe=./sdrprobe
failures=0
checks=0

# Every assertion counts itself, so the suite can say how much it proved -- the
# same contract tests/check.h gives the unit suites.
fail() {
    printf '    FAIL  %s\n' "$1" >&2
    failures=$((failures + 1))
}

checked() {
    checks=$((checks + 1))
}

# --- Capture availability -------------------------------------------------
skips=0

skip() {
    printf '    SKIP  %s\n' "$1"
    skips=$((skips + 1))
}

# Guard a group of assertions on the captures they need. Returns success when
# every one is present; otherwise records one skip per missing capture and
# returns failure, so the caller reads:
#
#     if have testfiles/foo.bin; then ... fi
#
# Assertions inside do not run when a prerequisite capture is missing.
have() {
    have_missing=''
    for have_f in "$@"; do
        [ -f "$have_f" ] || have_missing="$have_missing $have_f"
    done
    [ -z "$have_missing" ] && return 0

    for have_f in $have_missing; do
        skip "${have_f##*/} is absent from the external capture corpus"
    done
    return 1
}

# One line per pipeline: what ran, and what it found.
report() {
    printf '    %-30s %s\n' "$1" "$2"
}

# Run the probe with a time limit and hand back its output. A pipeline that
# hangs is a failure, not a wait.
run_again() {
    timeout -k 5 90 $probe "$@" 2>&1
}

# The same, once for each command line: whoever asks the same again is given
# the first run's output and its exit status. A capture is decoded once, then,
# however many groups have something to ask of it.
#
# `run_again` is for a run that has to happen: one that shows an answer
# repeats, one that leaves a file behind, and one over a file whose contents
# changed under the same name.
reports=$(mktemp -d)
trap 'rm -rf "$reports"' EXIT
trap 'exit 130' INT TERM

run() {
    run_key=$reports/$(printf '%s\n' "$@" | cksum | tr ' ' '-')
    if [ ! -f "$run_key.status" ]; then
        run_again "$@" >"$run_key"
        echo $? >"$run_key.status"
    fi
    cat "$run_key"
    return "$(cat "$run_key.status")"
}

if [ ! -x "$probe" ]; then
    echo "pipeline: build $probe first (make all)" >&2
    exit 2
fi

# --- The groups ------------------------------------------------------------
#
# A `"$1"` that starts a command in them is `run` or `run_again`.
#
# Each is a suite to make, `check-pipelines-<name>`, so they can run beside one
# another. What asks about one capture is in one group, because a report is kept
# for the group that made it. Named on the command line; all of them if none is.

# GSM: bursts, what a cell says, the survey of one and the refinements.
group_gsm() {
# --- GSM: a capture must still decode its own BSIC ------------------------
#
# The two GSM captures are the only checks a wrong SCH field layout cannot
# satisfy: the synthetic round trip in check-gsm-dsp passes against any layout
# the encoder shares, but these were recorded off the air and their BSIC is a
# fact about the world.
check_gsm() {
    capture=$1
    arfcn=$2
    expected=$3
    have "$capture" || return 0
    checked
    output=$(run headless --file "$capture" --arfcn "$arfcn" --decode --once)
    decodes=$(printf '%s\n' "$output" | grep -c "^SCH ")
    wrong=$(printf '%s\n' "$output" | grep "^SCH " | grep -cv "BSIC $expected ")

    if [ "$decodes" -lt 5 ]; then
        fail "$capture decoded $decodes SCH bursts, expected at least 5"
        return
    fi
    if [ "$wrong" -ne 0 ]; then
        fail "$capture reported $wrong bursts with a BSIC other than $expected"
        return
    fi
    # The frame number has to advance: a decoder returning a constant would
    # otherwise satisfy everything above.
    distinct=$(printf '%s\n' "$output" | grep "^SCH " |
               sed -n 's/.*frame \([0-9]*\).*/\1/p' | sort -u | wc -l)
    if [ "$distinct" -lt 2 ]; then
        fail "$capture reported one frame number across $decodes decodes"
        return
    fi
    report "$(basename "$capture")" \
        "$decodes bursts, BSIC $expected, $distinct frame numbers"
}

printf '  GSM decode\n'
check_gsm testfiles/gsm_arfcn_73.bin 73 56
check_gsm testfiles/gsm_arfcn_69.bin 69 59

# --- Past the SCH: what the cell is saying --------------------------------
#
# The SCH gives a cell's identity code and its clock. One layer further, the
# BCCH says which network it belongs to. Nothing here needs ground truth: the
# Fire code is 40 parity bits over 184, so a block that passes is right or is a
# one-in-a-million-million accident -- and MCC 268 is Portugal, where the
# capture was recorded.
printf '  Broadcast\n'
broadcast() {
    "$1" headless --file testfiles/gsm_arfcn_69.bin --arfcn 69 --decode --once
}
if have testfiles/gsm_arfcn_69.bin; then
checked
bcch=$(broadcast run | grep "^BCCH ")
blocks=$(printf '%s\n' "$bcch" | grep -c "^BCCH ")
if [ "$blocks" -lt 3 ]; then
    fail "ARFCN 69 gave $blocks broadcast blocks, expected several"
elif ! printf '%s\n' "$bcch" | grep -q "MCC 268 MNC 03"; then
    fail "the network came back as something other than MCC 268 MNC 03; the
          capture was recorded in Portugal and 40 parity bits stand behind it"
elif ! printf '%s\n' "$bcch" | grep -q "System Information 3 .*LAC 4010  CI 5131"; then
    fail "System Information 3 did not report LAC 4010 and Cell Identity 5131"
else
    report "gsm_arfcn_69.bin" "$blocks blocks, MCC 268 MNC 03, CI 5131"
fi

# The cell's own neighbour list names ARFCN 73 -- which is the other capture in
# testfiles/, recorded from that neighbour. Two independent recordings agreeing
# about the shape of the network is worth more than either alone.
checked
if ! printf '%s\n' "$bcch" | grep "System Information 2 " | grep -qw 73; then
    fail "System Information 2 did not list ARFCN 73 among the neighbours"
else
    report "neighbour list" "names ARFCN 73, the other capture"
fi

# The same capture, the same messages. A decode that varies is a decode that
# cannot be diffed against yesterday.
checked
if [ "$(broadcast run_again | grep '^BCCH ')" != "$bcch" ]; then
    fail "the same capture broadcast differently the second time"
else
    report "run twice" "identical messages"
fi
fi

# A second cell, recorded a year after the first two and from a different
# operator. Its BCC is 6 where ARFCN 69's is 3, so the bursts are found by a
# different training sequence -- which is what says the demodulator generalises
# rather than fitting the one cell it was written against.
if have testfiles/gsm_arfcn_113.bin; then
checked
other=$(run headless --file testfiles/gsm_arfcn_113.bin --arfcn 113 --decode \
            --once | grep "^BCCH ")
if ! printf '%s\n' "$other" | grep -q "MCC 268 MNC 06 .*LAC 8420  CI 16134"; then
    fail "ARFCN 113 did not report MCC 268 MNC 06, LAC 8420, Cell 16134"
else
    report "gsm_arfcn_113.bin" \
        "$(printf '%s\n' "$other" | grep -c "^BCCH ") blocks, MNC 06, CI 16134"
fi
fi

# --- The survey, read by a program rather than clicked at -----------------
#
# The survey was the one view with no way in from a script: an agent could
# check its arithmetic but not the thing that matters -- given this signal,
# does it report the right candidates? A capture holds one tuning, so the
# survey of it is one step, and the answer is the same every run.
printf '  Survey\n'
survey_gsm() {
    "$1" headless --file testfiles/gsm_arfcn_69.bin --frequency 948.4M \
        --survey --once
}
if have testfiles/gsm_arfcn_69.bin; then
checked
survey=$(survey_gsm run)
candidates=$(printf '%s\n' "$survey" | grep -c "^candidate ")
carriers=$(printf '%s\n' "$survey" | sed -n 's/^survey carriers \([0-9]*\)$/\1/p')
centre=$(printf '%s\n' "$survey" | grep "^candidate " | head -1 | cut -d' ' -f5)

# ARFCN 69's own carrier, and ARFCN 63 beside it. 63 is really there -- the
# cell's System Information 2, decoded from this same capture by an entirely
# different chain, lists it among its neighbours -- and until the extent walk
# was bounded the survey could not report it: a maximum with no -20 dB point of
# its own ran to the ends of the array and was left with no measurable floor.
# Two subsystems agreeing on a channel is corroboration a survey cannot give
# itself, which is why it is asserted here (.scratch/survey-extent/).
if [ "$candidates" -lt 1 ]; then
    fail "the GSM capture surveyed to no candidates at all"
elif [ "${carriers:-0}" -lt 1 ]; then
    fail "ARFCN 69's carrier came back as ${carriers:-no} carriers"
elif [ "$centre" -lt 948700000 ] || [ "$centre" -gt 948900000 ]; then
    fail "the measured centre $centre Hz is not ARFCN 69's 948.8 MHz"
elif ! printf '%s\n' "$survey" | grep -q "GSM 900 / LTE B8 downlink"; then
    fail "the survey did not look the carrier up in the band plan"
elif ! printf '%s\n' "$survey" | grep -qE "^candidate 9476[0-9]{5} "; then
    fail "ARFCN 63 at 947.63 MHz is not reported; the extent walk lost it"
else
    report "gsm_arfcn_69.bin" \
        "$candidates candidates incl. ARFCN 63, centre $centre Hz"
fi

# Byte for byte the same, twice. A survey an agent cannot diff against
# yesterday's is a survey it cannot use to notice anything.
checked
if [ "$(survey_gsm run_again)" != "$survey" ]; then
    fail "the same capture surveyed differently the second time"
else
    report "run twice" "identical output"
fi
fi

printf '  Flags\n'
if have testfiles/gsm_arfcn_73.bin; then
checked
quiet=$(run headless --file testfiles/gsm_arfcn_73.bin --arfcn 73 --decode \
            --once --gsm-features none | grep -c "^SCH ")
loud=$(run headless --file testfiles/gsm_arfcn_73.bin --arfcn 73 --decode \
           --once --gsm-features filter,finecfo,trellis | grep -c "^SCH ")
if [ "$loud" -le "$quiet" ]; then
    fail "the SCH refinements decoded $loud bursts against $quiet without them"
else
    report "--gsm-features" "$loud bursts against $quiet without them"
fi
fi
}

# LTE and 5G.
group_cells() {
# --- LTE: the whole path, cell and message --------------------------------
# --earfcn picks the carrier and with it LTE's 1.92 MS/s grid; the search
# reads the identity off the two synchronisation signals and the broadcast
# channel off the frame they locate. The identity and the frame number are
# both asserted, and both are numbers this code has had wrong while every
# synthetic check passed.
printf '  LTE decode\n'
check_lte() {
have testfiles/lte_b20_pci28.bin || return 0
checked
lte=$(run headless --file testfiles/lte_b20_pci28.bin --earfcn 6200 \
          --decode --once)
mibs=$(printf '%s\n' "$lte" | grep -c "^MIB ")
if ! printf '%s\n' "$lte" | grep -q "^LTE  cell 28 (N_ID_1 9, N_ID_2 1)"; then
    fail "lte_b20_pci28 did not read cell 28; got: $(printf '%s\n' "$lte" |
         grep '^LTE  cell ' | head -1)"
elif [ "$mibs" -lt 20 ]; then
    fail "lte_b20_pci28 decoded $mibs broadcast messages, expected at least 20"
elif ! printf '%s\n' "$lte" |
        grep -q "^MIB  50 blocks (9.00 MHz)  PHICH normal 1/6.*2 antenna"; then
    fail "lte_b20_pci28 did not read a 50-block, 2-port cell"
else
    # The frame number has to advance: one block is 6.83 frames, so
    # consecutive messages step by six or seven and nothing else. A decoder
    # returning a constant would satisfy everything above.
    sfns=$(printf '%s\n' "$lte" | sed -n 's/^MIB .*SFN \([0-9]*\) .*/\1/p')
    bad=$(printf '%s\n' "$sfns" | awk 'NR>1 {d=($1-p+1024)%1024;
          if (d!=6 && d!=7) n++} {p=$1} END {print n+0}')
    if [ "$bad" -gt 1 ]; then
        fail "the frame number stepped wrongly $bad times"
    else
        report "lte_b20_pci28.bin" \
               "cell 28, $mibs messages, 50 blocks, 2 ports"
    fi
fi

# Two cells on one primary sequence: the search names 59, and 158 is under it.
if have testfiles/lte_b7_two_cells.bin; then
    checked
    lte=$(run headless --file testfiles/lte_b7_two_cells.bin --earfcn 2950 \
              --decode --once)
    if printf '%s\n' "$lte" | grep -q "^LTE  cell 59 " &&
       printf '%s\n' "$lte" | grep -q "^LTE  also cell 158 here"; then
        report "lte_b7_two_cells.bin" "cell 59, and 158 under it"
    else
        fail "lte_b7_two_cells did not read 59 and 158; got: \
$(printf '%s\n' "$lte" | grep '^LTE  ')"
    fi
fi

# An LTE run is refused on any sample rate but LTE's own: the plugin's
# arithmetic is that grid, and resampling silently would be worse than saying
# no (ADR-0014).
checked
if run headless --technology lte --sample-rate 2M --decode --once \
       --file testfiles/lte_b20_pci28.bin | grep -q "^Usage:"; then
    report "--technology lte" "refuses a sample rate that is not 1.92 MS/s"
else
    fail "--technology lte accepted a sample rate other than 1.92 MS/s"
fi

# A band scan needs a receiver and cannot share stdout with a decode; both
# refusals are the command line's, so they can be checked without one.
checked
if run headless --lte-scan 20 --file testfiles/lte_b20_pci28.bin |
       grep -q "^Usage:"; then
    report "--lte-scan" "refuses a capture; a scan needs a receiver"
else
    fail "--lte-scan accepted a capture"
fi
}
check_lte

# A 5G band scan over a capture: one tuning, three cells sharing one frequency
# and each on a different primary sequence. The sequences are what this checks:
# the unit suite plants its cells with the search's own.
check_nr() {
    nr=testfiles/nr_n78_three_cells.bin
    have "$nr" "${nr%.bin}.json" || return 0
    checked
    out=$(run headless --nr-scan 78 --file "$nr" --frequency 3619M)
    cells=$(printf '%s\n' "$out" | sed -n 's/^cell [0-9]* \([0-9]*\) \([0-9]*\) .*/\1:\2/p' |
            sort | tr '\n' ' ')
    if [ "$cells" = "3620640000:190 3620640000:191 3620640000:402 " ]; then
        report "nr_n78_three_cells.bin" "cells 190, 191 and 402 at 3620.64 MHz"
    else
        fail "nr_n78_three_cells.bin read '$cells'"
    fi
    # One carrier, so three messages that say the same.
    checked
    said=$(printf '%s\n' "$out" | grep -c "^mib 7930 [0-9]* block [0-9] offset 4 spacing 30 dmrs 2 control 12 search 5 sib1 1 barred 0$")
    if [ "$said" -eq 3 ]; then
        report "nr_n78_three_cells.bin" "all three broadcasts read, and agree"
    else
        fail "nr_n78_three_cells.bin: $said of 3 broadcasts read as they should"
    fi
    # Neither at another tuning, nor at another rate.
    checked
    if run headless --nr-scan 78 --file "$nr" --frequency 3564M >/dev/null 2>&1; then
        fail "nr_n78_three_cells.bin was taken for a tuning it does not have"
    else
        report "nr_n78_three_cells.bin" "refused at another tuning"
    fi
    lte=testfiles/lte_b20_pci28.bin
    if have "$lte" "${lte%.bin}.json"; then
        checked
        if run headless --nr-scan 78 --file "$lte" --frequency 3564M >/dev/null 2>&1; then
            fail "lte_b20_pci28.bin was scanned for 5G at 1.92 MS/s"
        else
            report "lte_b20_pci28.bin" "refused, at 1.92 MS/s"
        fi
    fi

    checked
    if printf '%s\n' "$out" | grep -q "^sib1 7930 190 unasked looks 0$"; then
        report "nr_n78_three_cells.bin" "too narrow to say whose they are"
    else
        fail "nr_n78_three_cells.bin did not say its operators were unasked"
    fi

    # Twice the rate has room for SIB1, and so for whose cell each is.
    wide=testfiles/nr_n78_control.bin
    if have "$wide" "${wide%.bin}.json"; then
        checked
        out=$(run headless --nr-scan 78 --file "$wide" --frequency 3619M \
                  --sample-rate 30720000)
        said=$(printf '%s\n' "$out" |
               grep -c "^sib1 7930 [0-9]* read looks 1 band 78 operator 268-03$")
        if [ "$said" -eq 3 ]; then
            report "nr_n78_control.bin" "all three cells are 268-03's"
        else
            fail "nr_n78_control.bin: $said of 3 cells said whose they are"
        fi
        checked
        said=$(printf '%s\n' "$out" |
               grep -c "^si 7930 [0-9]* blocks 3/160 2/160 4/160 5/160$")
        if [ "$said" -eq 3 ]; then
            report "nr_n78_control.bin" "SIB2 to SIB5 listed, all broadcast"
        else
            fail "nr_n78_control.bin: $said of 3 cells listed their blocks"
        fi
        checked
        if run headless --nr-scan 78 --file "$wide" --frequency 3619M >/dev/null 2>&1; then
            fail "nr_n78_control.bin was taken for half its rate"
        else
            report "nr_n78_control.bin" "refused at half its rate"
        fi
    fi

    # Neither cell here reads from one transmission of its message.
    repeats=testfiles/nr_n78_repeats.bin
    if have "$repeats" "${repeats%.bin}.json"; then
        checked
        said=$(run headless --nr-scan 78 --file "$repeats" --frequency 3727.2M \
                   --sample-rate 30720000 |
               grep -c "^sib1 8004 \(703\|981\) read looks 1 band 78 operator 268-06$")
        if [ "$said" -eq 2 ]; then
            report "nr_n78_repeats.bin" "cells 703 and 981 are 268-06's, added up"
        else
            fail "nr_n78_repeats.bin: $said of 2 cells said whose they are"
        fi
    fi

    # And at 15 kHz, where that takes four times the search's rate.
    slow=testfiles/nr_n28_control.bin
    if have "$slow" "${slow%.bin}.json"; then
        checked
        said=$(run headless --nr-scan 28 --file "$slow" --frequency 783.75M \
                   --sample-rate 30720000 |
               grep -c "^sib1 1959 19[01] read looks 1 band 28 operator 268-03$")
        if [ "$said" -eq 2 ]; then
            report "nr_n28_control.bin" "cells 190 and 191 are 268-03's"
        else
            fail "nr_n28_control.bin: $said of 2 cells said whose they are"
        fi
    fi

    # The weaker cell's is under the stronger's, which has to be taken out.
    under=testfiles/nr_n28_loud_symbol.bin
    if have "$under" "${under%.bin}.json"; then
        checked
        said=$(run headless --nr-scan 28 --file "$under" --frequency 760.95M \
                   --sample-rate 30720000 |
               grep -c "^sib1 1902 14[46] read looks 1 .*operator 268-06$")
        if [ "$said" -eq 2 ]; then
            report "nr_n28_loud_symbol.bin" "cells 144 and 146 are 268-06's"
        else
            fail "nr_n28_loud_symbol.bin: $said of 2 cells said whose they are"
        fi
    fi

    # Its secondary sequence does not stand clear, so the search passes it by.
    beside=testfiles/nr_n28_passed_by.bin
    if have "$beside" "${beside%.bin}.json"; then
        checked
        if run headless --nr-scan 28 --file "$beside" --frequency 760.95M \
               --sample-rate 30720000 |
           grep -q "^sib1 1902 146 read looks 1 .*operator 268-06$"; then
            report "nr_n28_passed_by.bin" "cell 146 is found beside 144"
        else
            fail "nr_n28_passed_by.bin: cell 146 was passed by"
        fi
    fi

    # A band of 15 kHz blocks, at half the rate, and a cell with no SIB1.
    low=testfiles/nr_n28_no_sib1.bin
    if have "$low" "${low%.bin}.json"; then
        checked
        out=$(run headless --nr-scan 28 --file "$low" --frequency 760.95M)
        said=$(printf '%s\n' "$out" |
               grep -c "^mib 1902 \(930 block [0-9] offset 31 spacing 15 .* sib1 0 barred 0\|14[46] block [0-9] offset 0 spacing 15 .* sib1 1 barred 1\)$")
        if [ "$said" -eq 3 ]; then
            report "nr_n28_no_sib1.bin" "930 has no SIB1, 144 and 146 are barred"
        else
            fail "nr_n28_no_sib1.bin: $said of 3 broadcasts read as they should"
        fi
        checked
        if printf '%s\n' "$out" | grep -q "^sib1 1902 930 absent looks 0$" &&
           printf '%s\n' "$out" | grep -q "^sib1 1902 146 unasked looks 0$"; then
            report "nr_n28_no_sib1.bin" "absent is told from not asked for"
        else
            fail "nr_n28_no_sib1.bin did not say which SIB1 is absent"
        fi
    fi

    # A cell the sweep finds and does not read, so it has to be asked again.
    weak=testfiles/nr_n78_weak_cell.bin
    have "$weak" "${weak%.bin}.json" || return 0
    checked
    out=$(run headless --nr-scan 78 --file "$weak" --frequency 3729M)
    if printf '%s\n' "$out" | grep -q '^cell 8004 3727200000 652 .* read$'; then
        report "nr_n78_weak_cell.bin" "cell 652 read when asked again"
    else
        fail "nr_n78_weak_cell.bin: cell 652 did not read"
    fi
    # The same with samples for the sweep and no more: in question, not gone.
    checked
    cut=$(mktemp -d)
    head -c 5242880 "$weak" >"$cut/cut.bin"
    cp "${weak%.bin}.json" "$cut/cut.json"
    out=$(run_again headless --nr-scan 78 --file "$cut/cut.bin" \
              --frequency 3729M)
    if printf '%s\n' "$out" | grep -q '^cell 8004 3727200000 652 .* unasked$'; then
        report "nr_n78_weak_cell.bin" "and is unasked, not dropped, cut short"
    else
        fail "nr_n78_weak_cell.bin cut short lost cell 652"
    fi
    checked
    head -c 1048576 "$weak" >"$cut/cut.bin"
    if run_again headless --nr-scan 78 --file "$cut/cut.bin" \
           --frequency 3729M >/dev/null 2>&1; then
        fail "a capture too short for a look was reported as searched"
    else
        report "nr_n78_weak_cell.bin" "refused when shorter than a look"
    fi
    rm -rf "$cut"
}
check_nr

# The whole of a cell, and the message only a recording of the whole can hold.
# It is the only thing here that tells a misplaced control channel from a right
# one: the unit suites write a subframe with the reader's own layout.
#
# Three numbers in the sidecar say which mast this is. They are compared and
# never printed, because this output gets pasted.
check_lte_wide() {
    wide=testfiles/lte_b20_wide.bin
    have "$wide" "${wide%.bin}.json" || return 0
    field() {
        sed -n "s/.*\"$1\": *\([0-9][0-9]*\).*/\1/p" "${wide%.bin}.json"
    }
    pci=$(field cell_identity_pci)
    area=$(field sib1_tracking_area)
    cell=$(field sib1_cell_identity)
    checked
    if [ -z "$pci" ] || [ -z "$area" ] || [ -z "$cell" ]; then
        fail "lte_b20_wide.json does not say which cell it holds"
        return
    fi
    output=$(run headless --file "$wide" --earfcn 6300 \
                 --sample-rate 15360000 --decode --once)

    if printf '%s\n' "$output" | grep -q "^LTE  cell $pci (" &&
       printf '%s\n' "$output" |
           grep -q "^MIB  50 blocks (9.00 MHz)  PHICH normal 1 .*2 antenna"; then
        report "lte_b20_wide.bin" "the cell read live, through a decimated copy"
    else
        fail "lte_b20_wide did not read the cell and width it read live"
    fi

    checked
    said=$(printf '%s\n' "$output" | grep "^SIB1 ")
    case $said in
    "SIB1  MCC 268 MNC 01  TAC $area  cell identity $cell  band 20  not barred")
        report "lte_b20_wide.bin" "SIB1: MCC 268 MNC 01, band 20" ;;
    "")
        fail "lte_b20_wide read no System Information Block 1" ;;
    *)
        fail "lte_b20_wide read a SIB1 that is not this cell's" ;;
    esac

    checked
    if printf '%s\n' "$output" |
           grep -q "^SI    SIB 2,3,5 every 80 ms; all broadcast" &&
       printf '%s\n' "$output" |
           grep -q "^5G    offered; frequencies: the cell sends none"; then
        report "lte_b20_wide.bin" "SIB2: 5G offered, and no SIB24 listed"
    else
        fail "lte_b20_wide did not read what its cell says about 5G"
    fi
}
check_lte_wide

# A cell that names the 5G frequencies around it. Its SIB24 comes every 640 ms,
# which is 150 blocks of this rate to the sample, so it is cut by the end of a
# block every time and only joining two reads it.
if have testfiles/lte_b7_wide_sib24.bin testfiles/lte_b7_wide_sib24.json; then
checked
output=$(run headless --file testfiles/lte_b7_wide_sib24.bin \
             --sample-rate 30720000 --frequency 2660M --technology lte \
             --decode --once)
line=$(printf '%s\n' "$output" | grep "^5G    offered; frequencies: ")
if printf '%s\n' "$line" | grep -q "3620.64 MHz.*band 78" &&
   printf '%s\n' "$line" | grep -q "783.75 MHz.*band 28"; then
    report "lte_b7_wide_sib24.bin" "SIB24: 3620.64 and 783.75 MHz"
else
    fail "lte_b7_wide_sib24 did not name its two 5G frequencies: $line"
fi
# Cut short of SIB24, it still lists the blocks and says that one is missing.
cut=$(mktemp -d)
head -c 8388608 testfiles/lte_b7_wide_sib24.bin >"$cut/cut.bin"
cp testfiles/lte_b7_wide_sib24.json "$cut/cut.json"
output=$(run headless --file "$cut/cut.bin" --sample-rate 30720000 \
             --frequency 2660M --technology lte --decode --once)
if printf '%s\n' "$output" | grep -q "^SI .*24 every 640 ms" &&
   printf '%s\n' "$output" | grep -q "^5G .*and they were missed"; then
    report "lte_b7_wide_sib24.bin" "and is listed, and missed, cut short"
else
    fail "lte_b7_wide_sib24 cut short lost its list of blocks"
fi
rm -rf "$cut"
fi
}

# Everything else with a capture of its own, and the recording.
group_others() {
# FM broadcast and RDS. The whole chain in one command: discriminator, pilot,
# subcarrier, block code, group parser. Two facts are asserted rather than one,
# because a name alone could come from a decoder with its differential the
# wrong way round -- the programme type lives in a different block of every
# group and has nothing to do with the name, and TSF is a news station.
printf '  FM RDS decode\n'
check_fm() {
have testfiles/fm_rds_tsf.bin || return 0
checked
fm=$(run headless --file testfiles/fm_rds_tsf.bin --sample-rate 2048000 \
         --frequency 89.5M --technology fm --decode --once)
if ! printf '%s\n' "$fm" | grep -q "^FM   station 0x8343"; then
    fail "fm_rds_tsf did not identify TSF; got: $(printf '%s\n' "$fm" |
         grep '^FM ' | head -1)"
fi
checked
if ! printf '%s\n' "$fm" | grep -q '^RDS  " TSF    "'; then
    fail "fm_rds_tsf did not name the station; got: $(printf '%s\n' "$fm" |
         grep '^RDS ' | head -1)"
fi
checked
if ! printf '%s\n' "$fm" | grep -q "news, carries traffic announcements"; then
    fail "fm_rds_tsf did not read the programme type; got: $(
         printf '%s\n' "$fm" | grep '^RDS ' | head -1)"
fi
# And it says which frequency it read the station at, which is how a capture
# tuned somewhere other than its sidecar claims would show up. The last one
# was tuned 100 kHz off the station for three days without anything noticing.
checked
if ! printf '%s\n' "$fm" | grep -q "^FM   station 0x8343  89.500 MHz"; then
    fail "fm_rds_tsf is not tuned to the station; got: $(printf '%s\n' "$fm" |
         grep '^FM ' | head -1)"
fi
report "fm_rds_tsf.bin" "station 0x8343 at 89.500, TSF, news"

# And the same capture twice gives the same answer, which a chain carrying
# state across blocks is the natural place to lose.
checked
fm2=$(run_again headless --file testfiles/fm_rds_tsf.bin \
          --sample-rate 2048000 --frequency 89.5M --technology fm --decode --once)
if [ "$fm" != "$fm2" ]; then
    fail "fm_rds_tsf decoded differently the second time"
fi
report "run twice" "identical output"
}
check_fm

# --- WiFi: the networks on a channel ---------------------------------------
# What the networks are called is in the sidecar. It is compared and never
# printed: they are other people's, and this output gets pasted.
if have testfiles/wifi_ch11.bin testfiles/wifi_ch11.json; then
printf '  WiFi decode\n'
decode_wifi() {
    run headless --file testfiles/wifi_ch11.bin --frequency 2462M \
        --technology wifi --decode --once "$@"
}
heard=$(mktemp -d)
decode_wifi --wifi-names >"$heard/named"
decode_wifi >"$heard/bare"
checked
if said=$(python3 - "$heard" testfiles/wifi_ch11.json <<'EOF'
import json, re, sys
folder, sidecar = sys.argv[1:]
want = json.load(open(sidecar))["wifi_expected"]
row = re.compile(r'network (\d+) \d+ "([^"]*)" \S+ frames \d+ \w+ (\S+) (.*)')
named = open(folder + "/named", errors="replace").read()
got = {(m[3], m[4], int(m[1]), m[2]) for m in map(row.match,
       named.splitlines()) if m}
expected = {(n["address"], n["name"], n["channel"], n["security"])
            for n in want["networks"]}
bare = open(folder + "/bare", errors="replace").read()
read = re.search(r"^frames read (\d+)", bare, re.M)
told = [n for n in want["networks"] if n["address"] in bare
        or (len(n["name"]) > 3 and n["name"] in bare)]
if got != expected:
    sys.exit("%d of %d networks" % (len(got & expected), len(expected)))
if not read or int(read[1]) < want["frames_read"]:
    sys.exit("%s frames read" % (read[1] if read else "no"))
if told or re.search(r"(?:[0-9a-f]{2}:){5}", bare):
    sys.exit("a report nobody asked names of has some")
print("%d networks as its sidecar says, and none named unasked"
      % len(expected))
EOF
)
then
    report "wifi_ch11.bin" "$said"
else
    fail "wifi_ch11 did not give what its sidecar says, or said too much"
fi
rm -rf "$heard"
fi

# --- TETRA: whose network is this -----------------------------------------
printf '  TETRA decode\n'
decode_tetra() {
    "$1" headless --file "$2" --technology tetra --sample-rate 2000000 \
        --decode --once
}

# Two captures, two cells, and that is the assertion rather than a convenience.
# The broadcast channel is scrambled with the network's own colour code, which
# has to be read out of the synchronization block first -- so a decoder that
# hardcoded a colour code would read one of these and fail the other. It is the
# same argument that gives the GSM set three captures for three BCCs.
for pair in "tetra_cc17.bin:17:4375" "tetra_cc32.bin:32:4658"; do
    file=${pair%%:*}
    rest=${pair#*:}
    colour=${rest%%:*}
    la=${rest#*:}
    have "testfiles/$file" || continue
    checked
    tetra=$(decode_tetra run "testfiles/$file")
    line=$(printf '%s\n' "$tetra" | grep "^TETRA  MCC" | head -1)
    if [ -z "$line" ]; then
        fail "$file decoded no TETRA identity at all"
    elif ! printf '%s\n' "$line" | grep -q "MCC 268  MNC 3  colour $colour  LA $la"; then
        fail "$file read: $line"
    elif printf '%s\n' "$tetra" | grep -q "none with the parity"; then
        fail "$file had a block whose parity did not check"
    else
        report "$file" "MCC 268 MNC 3, colour $colour, LA $la"
    fi
done

# Byte for byte the same twice: the chain is stateless per block, so anything
# that varies between runs is a bug rather than the air.
if have testfiles/tetra_cc17.bin; then
checked
if [ "$(decode_tetra run testfiles/tetra_cc17.bin)" != \
     "$(decode_tetra run_again testfiles/tetra_cc17.bin)" ]; then
    fail "the same TETRA capture decoded differently the second time"
else
    report "run twice" "identical output"
fi
fi

# --- ADS-B: frames, and a position that needed two of them ----------------
printf '  Mode S decode\n'
decode_adsb() {
    "$1" headless --file testfiles/adsb_cpr_pair.bin --technology adsb \
        --decode --once
}
if have testfiles/adsb_cpr_pair.bin; then
checked
adsb=$(decode_adsb run)
frames=$(printf '%s\n' "$adsb" | grep -cE "^[0-9][0-9]:[0-9][0-9]:[0-9][0-9] ")
positions=$(printf '%s\n' "$adsb" | grep -c "lat ")
if [ "$frames" -lt 5 ]; then
    fail "adsb_cpr_pair decoded $frames frames, expected at least 5"
elif [ "$positions" -lt 1 ]; then
    fail "adsb_cpr_pair resolved no CPR position; the even/odd pairing cache is
          the reason this capture is kept"
else
    report "adsb_cpr_pair.bin" "$frames frames, $positions resolved position(s)"
fi

# The same capture must decode the same messages every time. It did not until
# headless playback was made lossless: the block slot overwrites by design
# (ADR-0002), the idle poll is longer than the 65.5 ms a block covers, and the
# count fell from 6 to 1 on a busy machine. Every assertion above is worthless
# if this one fails -- they would pass or fail with the machine's load.
checked
again=$(decode_adsb run_again | grep -cE "^[0-9][0-9]:[0-9][0-9]:[0-9][0-9] ")
if [ "$again" -ne "$frames" ]; then
    fail "the same capture decoded $frames frames and then $again: headless
          playback is dropping blocks, so no count here means anything"
else
    report "run twice" "$again frames again"
fi
fi

printf '  Survey\n'
# A Mode S capture surveys to its carrier, and the reason it did not is worth
# keeping. "Mode S is pulses: there is no carrier standing above anything" was
# false -- a train of pulses is amplitude modulation on a carrier -- but the
# survey still reported nothing, because that carrier has no -20 dB point of
# its own in this capture and an unbounded extent walk left it with no floor
# to measure (ADR-0017). Bounded, it is found at 1090 MHz, which the six
# decoded frames from the same capture corroborate.
if have testfiles/adsb_cpr_pair.bin; then
checked
adsb_survey=$(run headless --file testfiles/adsb_cpr_pair.bin --survey --once)
adsb_hz=$(printf '%s\n' "$adsb_survey" | grep "^candidate " | head -1 | cut -d' ' -f2)
if [ -z "$adsb_hz" ]; then
    fail "the Mode S capture surveyed to no candidate; 1090 MHz is there"
elif [ "$adsb_hz" -lt 1089500000 ] || [ "$adsb_hz" -gt 1090500000 ]; then
    fail "the Mode S capture's candidate is at $adsb_hz Hz, not 1090 MHz"
else
    report "adsb_cpr_pair.bin" "the 1090 MHz carrier at $adsb_hz Hz"
fi
fi

# --- Recording: the file and the sidecar that explains it -----------------
#
# Recording tees off inside the acquisition thread, so a capture played back
# through it exercises the same path a live one takes.
printf '  Recording\n'
if have testfiles/adsb_cpr_pair.bin; then
checked
before=$(ls captures/ 2>/dev/null | wc -l)
run_again headless --file testfiles/adsb_cpr_pair.bin --record-seconds 1 \
    --technology adsb >/dev/null
recorded=$(ls -t captures/*.bin 2>/dev/null | head -1)
sidecar=${recorded%.bin}.json
if [ -z "$recorded" ] || [ "$(ls captures/ | wc -l)" -le "$before" ]; then
    fail "recording produced no capture"
else
    size=$(stat -c %s "$recorded")
    if [ ! -f "$sidecar" ]; then
        fail "recording produced no sidecar beside $recorded"
    elif ! grep -q '"provenance": "recorded by sdrprobe"' "$sidecar"; then
        fail "the sidecar does not claim its own provenance"
    elif ! grep -q '"technology": "adsb"' "$sidecar"; then
        fail "the sidecar did not record the technology it was told"
    elif ! grep -q '"short_blocks": 0' "$sidecar"; then
        fail "the recording reported gaps in a paced playback"
    elif [ "$size" -lt 3000000 ]; then
        fail "one second at 2 MS/s produced only $size bytes"
    else
        report "$(basename "$recorded")" "$size bytes, sidecar complete"
    fi
    rm -f "$recorded" "$sidecar"
fi
fi

# check-options proves the parser; this proves the program acts on it.
printf '  Flags\n'
if have testfiles/adsb_cpr_pair.bin; then
checked
if ! decode_adsb run | grep -q "End of capture."; then
    fail "--once did not stop at the end of the capture"
else
    report "--once" "stops at the end"
fi
fi
}

# The captures again, in 16 bits.
group_container() {
# --- A wider container: the same answers, and the same cost ---------------
#
# `.scratch/device-model/issues/01-a-format-change-moves-no-answer.md` asked
# for the built program over both corpora. build/testfiles16/ is testfiles/
# scaled into a 16-bit container by scripts/rescale_capture.c, exactly and
# losslessly; check-sample-format proves the two arrive as bit-identical floats
# once each is normalised by its own full scale.
#
# The first run of this found the container *did* move an answer -- not by
# amplitude, but because a block was SAMPLE_BLOCK_BYTES and therefore covered
# 32.8 ms instead of 65.5. gsm_arfcn_69 read two broadcast messages where it
# read seven, and LTE paid 55% more processing time for twice as many
# half-length blocks. Ticket 09 made the block SAMPLE_BLOCK_PAIRS instead, so a
# block is the same amount of signal on every container and the byte count
# follows from the device.
#
# What is asserted here is the result: the same decodes, not merely the same
# identities. If the block ever goes back to being counted in bytes, the
# broadcast check below is what fails.
check_wide_container() {
    corpus=build/testfiles16
    if [ ! -d "$corpus" ]; then
        skip "build/testfiles16 is absent; run make check-sample-format"
        return
    fi
    # The corpus is generated from testfiles/, so a capture missing there is
    # missing here too, and for the same reason.
    have "$corpus/gsm_arfcn_69.bin" "$corpus/tetra_cc17.bin" \
         "$corpus/lte_b20_pci28.bin" "$corpus/adsb_cpr_pair.bin" \
         "$corpus/fm_rds_tsf.bin" || return 0

    checked
    output=$(run headless --file "$corpus/gsm_arfcn_69.bin" --arfcn 69 \
                 --decode --once)
    if printf '%s\n' "$output" | grep -q "BSIC 59 (NCC 7, BCC 3)"; then
        report "gsm_arfcn_69 16-bit" "BSIC 59, the same identity"
    else
        fail "gsm_arfcn_69 at four bytes a pair: BSIC 59 not read"
    fi

    # The one ticket 09 exists for. Four BCCH bursts have to be found after the
    # SCH and inside one block, so this is the assertion that a block still
    # covers 65.5 ms of signal whatever the container.
    checked
    messages=$(printf '%s\n' "$output" | grep -c "^BCCH ")
    if printf '%s\n' "$output" | grep -q \
           "System Information 3  MCC 268 MNC 03  LAC 4010  CI 5131"; then
        report "gsm_arfcn_69 16-bit" "$messages broadcast messages, SI 3 among them"
    else
        fail "gsm_arfcn_69 at four bytes a pair: System Information 3 lost \
($messages message(s)) -- a block is covering less signal than it should"
    fi

    checked
    output=$(run headless --file "$corpus/tetra_cc17.bin" --technology tetra \
                 --sample-rate 2000000 --decode --once)
    if printf '%s\n' "$output" | grep -q "MCC 268  MNC 3  colour 17  LA 4375"; then
        report "tetra_cc17 16-bit" "MCC 268, colour 17, LA 4375"
    else
        fail "tetra_cc17 at four bytes a pair: the network identity moved"
    fi

    checked
    output=$(run headless --file "$corpus/lte_b20_pci28.bin" --technology lte \
                 --sample-rate 1920000 --decode --once)
    mibs=$(printf '%s\n' "$output" | grep -c "^MIB ")
    if printf '%s\n' "$output" | grep -q "cell 28 .*normal CP" &&
       printf '%s\n' "$output" | grep -q "2 antenna ports"; then
        report "lte_b20_pci28 16-bit" "cell 28, 2 ports, $mibs messages"
    else
        fail "lte_b20_pci28 at four bytes a pair: cell 28 / 2 ports not read"
    fi

    # Twice this many meant the block had halved, and cost 55% more time.
    checked
    if [ "$mibs" -le 40 ]; then
        report "lte_b20_pci28 16-bit" "$mibs blocks, not twice as many"
    else
        fail "lte_b20_pci28 at four bytes a pair: $mibs messages -- the block \
has halved again"
    fi

    checked
    output=$(run headless --file "$corpus/adsb_cpr_pair.bin" \
                 --technology adsb --decode --once)
    positions=$(printf '%s\n' "$output" | grep -c " POS ")
    if [ "$positions" -ge 1 ]; then
        report "adsb_cpr_pair 16-bit" "$positions position(s), CPR pairing intact"
    else
        fail "adsb_cpr_pair at four bytes a pair: no global position resolved"
    fi

    checked
    output=$(run headless --file "$corpus/fm_rds_tsf.bin" --sample-rate 2048000 \
                 --frequency 89.5M --technology fm --decode --once)
    if printf '%s\n' "$output" | grep -q "0x8343" &&
       printf '%s\n' "$output" | grep -q "TSF"; then
        report "fm_rds_tsf 16-bit" "station 0x8343, TSF"
    else
        fail "fm_rds_tsf at four bytes a pair: identification or name moved"
    fi
}

printf '  A wider container\n'
check_wide_container
}

# The SRD remote control, which is the longest single run, and the commands.
group_remote() {
# --- Who is looking ---------------------------------------------------------
#
# A bare run serves the Viewer (ADR-0029), and what went with the desktop
# window is refused by name rather than as a typo.
printf '  Who is looking\n'
check_commands() {
    # stdin closed and a capture named, so this needs no receiver and ends.
    checked
    if $probe --file testfiles/gsm_arfcn_69.bin --no-browser \
            --serve-port 18931 --duration 1 2>&1 |
            grep -q "127.0.0.1:18931"; then
        report "sdrprobe, bare" "serves the Viewer on this machine"
    else
        fail "a bare ./sdrprobe did not serve the Viewer"
    fi

    checked
    if $probe --screenshot shot.png 2>&1 | grep -q "went with the desktop"; then
        report "--screenshot" "refused by name"
    else
        fail "--screenshot was not refused by name"
    fi

    # `server` meant `web --no-browser` once, and is typed from memory.
    checked
    if $probe server 2>&1 | grep -q 'unknown command "server"'; then
        report "server" "refused by name"
    else
        fail "./sdrprobe server was not refused by name"
    fi
}
check_commands

# --- An SRD remote control at 434 MHz --------------------------------------
#
# The survey and decoder share no implementation path: the survey must place
# the carrier near 434.417 MHz, then the assembled decoder must recover full
# frames with the protocol header and trailer.
printf '  An SRD remote control at 434 MHz\n'
srd_remote_control_survey() {
    run headless --file "$1" --frequency "$2" --survey --once |
        grep "^candidate " | sort -k3 -g -r | head -1 | cut -d' ' -f2
}

check_srd_remote_control() {
    remote=testfiles/srd_remote_control_ook_a.bin
    have "$remote" || return 0

    checked
    hz=$(srd_remote_control_survey "$remote" 433.8M)
    if [ -z "$hz" ]; then
        fail "${remote##*/} surveyed to no candidate at all"
    elif [ "$hz" -lt 434367000 ] || [ "$hz" -gt 434467000 ]; then
        fail "${remote##*/} put the SRD remote control at $hz Hz, not near 434.417 MHz"
    else
        report "${remote##*/}" "the SRD remote control at $hz Hz, tuned 433.8M"
    fi

    # Headless decode over the assembled program
    checked
    decode_a=$(run headless --file "$remote" --technology srd --decode --once)
    frames_a=$(printf '%s\n' "$decode_a" | grep -c "^SRD ")
    if [ "$frames_a" -lt 4 ]; then
        fail "expected at least 4 SRD frames in $remote, got $frames_a"
    elif ! printf '%s\n' "$decode_a" | grep -Eq "3F( [0-9A-F][0-9A-F]){8} D4"; then
        fail "expected a full frame with the known header and trailer in $remote"
    else
        report "srd_remote_control_ook_a.bin" "$frames_a frames decoded"
    fi
}

check_srd_remote_control
}

[ $# -ne 0 ] || set -- gsm cells others container remote
what="assembled program: $*"
for group in "$@"; do
    case $group in
    gsm|cells|others|container|remote) "group_$group" ;;
    *) fail "no group called $group" ;;
    esac
done

if [ -n "${CHECK_TALLY:-}" ]; then
    printf '%d %d\n' "$checks" "$failures" >> "$CHECK_TALLY"
fi
# The summary says what was skipped as well as what passed. A suite that ran
# nothing and printed "ok" is the failure mode this whole mechanism creates, so
# the count is never hidden: green with skips is a weaker claim than green
# without them, and the reader is told which one they are holding.
if [ "$skips" -ne 0 ]; then
    tail=" ($skips skipped)"
else
    tail=""
fi
if [ "$failures" -ne 0 ]; then
    printf '  %-34s %4d checks   %d FAILED%s\n' "$what" "$checks" \
        "$failures" "$tail" >&2
    exit 1
fi
printf '  %-56s %4d checks   ok%s\n' "$what" "$checks" "$tail"
