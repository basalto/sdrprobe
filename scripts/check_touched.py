#!/usr/bin/env python3
"""Run the checks that cover what changed, and say what was skipped.

The full suite takes minutes and most of it has nothing to do with any one
change; most single suites take under a second. Running everything after every
edit is how a fast loop becomes a slow one, so this picks the suites that read
a file that changed, and runs them side by side.

The mapping is not maintained here. A suite covers what its rule in the
Makefile names, and what the compiler says its sources include. The rule alone
is not enough: an incomplete list breaks nothing visible, since every suite is
rebuilt every run, and on 2026-12-28 41 of 86 compiled suites had one.
A capture is matched by its name in a suite's own source. Any other file a
suite opens while it runs is covered only if its rule names it.

This is not the gate. It reports how many suites it skipped for exactly that
reason: a green tick over three of twenty-eight suites is worth what it says
and no more, and `make check` on push is what covers the rest.
"""

import os
import re
import shlex
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


# Stands in a suite's list of files when the rest of the list is not known.
UNKNOWN = None

JOBS = int(os.environ.get("CHECK_JOBS") or max(1, (os.cpu_count() or 4) // 2))


def make_output(*args):
    env = {k: v for k, v in os.environ.items()
           if k not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL")}
    return subprocess.run(["make", *args], cwd=ROOT, env=env,
                          capture_output=True, text=True).stdout


def declared_files():
    """{suite: [prerequisite paths]} for every check-* rule that is a suite.

    Asked of make rather than read out of the Makefile: a rule names its files
    through variables, $(wildcard), $(shell) and $(foreach), and one this
    failed to expand was a suite never picked, with nothing to say so.
    """
    # -q runs no recipe, and its exit status says only whether `help` is stale.
    # What follows a "|" has to exist first and is not something it covers.
    every = {match.group(1): match.group(2).split("|")[0].split()
             for match in re.finditer(r"^([\w./-]+):(?![:=])(.*)$",
                                      make_output("-pq", "help"), re.M)}

    def expand(prereqs):
        # A generated file stands for what it is generated from, as the
        # embedded page does for web/.
        out = []
        for q in prereqs:
            out.append(q)
            if q.startswith("build/"):
                out += expand(every.get(q, []))
        return out

    # A rule naming only other checks is an aggregate, and running one would
    # undo the whole point of picking.
    return {t: expand(p) for t, p in every.items() if t.startswith("check-")
            and not all(q.startswith("check-") for q in p)}


def compile_commands(targets, *options):
    """{target: [compiler argv]}, from what make says it would run.

    A target make could not reach is absent. -k is what keeps one rule naming
    a missing file from hiding every suite after it.
    """
    commands, target = {}, None
    trace = make_output("-n", "-k", "--trace", *options,
                        *targets).replace("\\\n", " ")
    for line in trace.splitlines():
        header = re.match(r"\S+:\d+: (?:update )?target '([^']+)'", line)
        if header:
            target = header.group(1)
            if target in targets:
                commands.setdefault(target, [])
            continue
        if target not in targets or " -o " not in line.replace("\t", " "):
            continue
        try:
            argv = shlex.split(line)
        except ValueError:
            continue
        if "-o" in argv and any(a.endswith(".c") for a in argv):
            commands[target].append(argv)
    return commands


def files_read(argv):
    """What the compiler reads for one command, or UNKNOWN if it cannot say."""
    at = argv.index("-o")
    result = subprocess.run(argv[:at] + argv[at + 2:] + ["-MM"], cwd=ROOT,
                            capture_output=True, text=True)
    if result.returncode:
        return UNKNOWN
    text = re.sub(r"^\S+:", "", result.stdout.replace("\\\n", " "), flags=re.M)
    return [os.path.normpath(f) for f in text.split()]


def lacks_command(prereqs, commands):
    """Whether a suite's compile command should have been seen and was not.

    `commands` is None for a suite make could not reach. A test source is
    compiled, so a suite naming one has a command.
    """
    return commands is None or (not commands and any(
        q.startswith("tests/") and q.endswith(".c") for q in prereqs))


def covered_files():
    """{suite: [every file it covers]}, UNKNOWN among them if some are not."""
    covers = declared_files()
    commands = compile_commands(list(covers))
    for suite, prereqs in covers.items():
        if lacks_command(prereqs, commands.get(suite)):
            prereqs.append(UNKNOWN)
    flat = [(t, argv) for t, argvs in commands.items() for argv in argvs]
    with ThreadPoolExecutor(JOBS) as pool:
        for (suite, _), read in zip(flat, pool.map(files_read,
                                                   [a for _, a in flat])):
            covers[suite] += [UNKNOWN] if read is UNKNOWN else read
    return covers


def capture_readers(files, rules):
    """The suites whose own source names one of these captures.

    By name without its extension: some suites add the folder and the .bin
    themselves, and a sidecar is read beside its capture.
    Headers are left out: check.h, which every suite reads, mentions one.
    """
    names = {Path(f).stem for f in files if f.startswith("testfiles/")}
    if not names:
        return set()
    sources = {q for covers in rules.values() for q in covers
               if q and q.startswith("tests/") and not q.endswith(".h")
               and (ROOT / q).is_file()}
    naming = {q for q in sources
              if any(n in (ROOT / q).read_text(errors="replace")
                     for n in names)}
    return {suite for suite, covers in rules.items()
            if naming.intersection(covers)}


def pick(files, rules):
    """The suites that cover these files."""
    # A suite the compiler could not read -- an include that is gone, say --
    # is picked for any source change: running it is what shows the error.
    source = any(f.startswith(("src/", "tests/", "scripts/")) for f in files)
    wanted = {target for target, covers in rules.items()
              if any(f in covers for f in files)
              or (source and UNKNOWN in covers)}
    wanted |= capture_readers(files, rules)
    # check-pipelines runs the built program over the captures, so it is the
    # one check that any source change can break and no source change names.
    if any(f.startswith("src/") for f in files) and "check-pipelines" in rules:
        wanted.add("check-pipelines")
    return sorted(wanted)


def repo_path(name):
    """A path as the Makefile spells it, however it was typed."""
    return os.path.relpath(os.path.abspath(name), ROOT)


def changed_files():
    def run(*args):
        out = subprocess.run(["git", "-C", str(ROOT), *args],
                             capture_output=True, text=True)
        return [l for l in out.stdout.splitlines() if l.strip()]
    # Working tree against the last commit, plus anything not yet added.
    return sorted(set(run("diff", "--name-only", "HEAD") +
                      run("ls-files", "--others", "--exclude-standard")))


def self_test():
    """One file for each way a rule can name it, and the suite it must pick."""
    cases = [
        ("src/core/sdr_dsp.c", "check-sdr-dsp"),         # by name
        ("src/core/sdr_dsp.c", "check-pipelines"),       # any source change
        ("scripts/probe_capture.h", "check-probe-capture"),   # a variable
        ("scripts/srd_report.c", "check-probe-sources"),      # $(wildcard)
        ("web/viewer.js", "check-web-layout"),                # $(shell)
        ("scripts/rescale_capture.c", "check-sample-format"),
        ("web/viewer.js", "check-viewer-link"),       # through a built file
        ("src/tech/lte_gold.h", "check-lte-session"),  # only by an #include
        ("scripts/check_touched.py", "check-touched-picks"),
    ]
    rules = covered_files()
    captures = [  # named, not required: the corpus is not in git
        ("testfiles/gsm_arfcn_69.bin", "check-gsm-session"),
        ("testfiles/gsm_arfcn_69.json", "check-capture-sidecar"),
        ("testfiles/tetra_cc17.bin", "check-sample-format"),  # no folder
        ("testfiles/tetra_cc32.bin", "check-pipelines"),
    ]
    total = failures = 0

    def check(ok, message):
        nonlocal total, failures
        total += 1
        if not ok:
            failures += 1
            print("  check-touched: " + message)

    for path, suite in cases:
        check((ROOT / path).exists(), "%s is gone; the case is stale" % path)
        check(suite in pick([path], rules),
              "%s does not pick %s" % (path, suite))
    for path, suite in captures:
        check(suite in pick([path], rules),
              "%s does not pick %s" % (path, suite))
    check("check-adsb-session" not in pick(["testfiles/tetra_cc17.bin"],
                                           rules),
          "a capture picks a suite that does not read it")
    for typed in ("./src/core/ppm.h", "src/core/../core/ppm.h",
                  str(ROOT / "src/core/ppm.h")):
        check(repo_path(typed) == os.path.relpath(ROOT / "src/core/ppm.h",
                                                  ROOT),
              "%s is not read as a path in the repository" % typed)
    check(pick(["README.md"], rules) == [], "a document picks a suite")
    check(not any("$" in (q or "") for p in rules.values() for q in p),
          "a prerequisite came back unexpanded")
    check(not any(UNKNOWN in p for p in rules.values()),
          "the compiler could not say what a suite reads")
    # One rule naming a missing file must not hide the suites after it.
    reached = compile_commands(["check-broken", "check-sdr-dsp"],
                               "--eval=check-broken: tests/gone.c")
    check(reached.get("check-sdr-dsp"), "a broken rule hides the next suite")
    check("check-broken" not in reached, "a broken rule looks readable")
    check(lacks_command(["tests/x.c"], None) and lacks_command([], None),
          "a suite make could not reach is taken as known")
    check(lacks_command(["tests/x.c"], []),
          "a test source with no command is taken as known")
    check(not lacks_command(["scripts/x.py"], []),
          "a suite that compiles nothing is taken as unknown")
    broken = {"check-x": ["tests/x.c", UNKNOWN]}
    check(pick(["src/core/ppm.h"], broken) == ["check-x"],
          "a suite nobody can read the includes of was not picked")

    tally = os.environ.get("CHECK_TALLY")
    if tally:
        with open(tally, "a") as handle:
            handle.write("%d %d\n" % (total, failures))
    print("  %-56s %5d checks   %s" %
          ("a changed file picks the suites that cover it", total,
           "%d FAILED" % failures if failures else "ok"))
    return 1 if failures else 0


def main(argv):
    if "--self-test" in argv:
        return self_test()
    files = [repo_path(f) for f in argv[1:]] or changed_files()
    if not files:
        print("nothing changed; nothing to check")
        return 0

    rules = covered_files()
    order = pick(files, rules)

    print("changed:")
    for f in files:
        print("   ", f)
    if not order:
        print("\nno check covers those files.")
        print("If they hold a decision, that is a gap, not a pass:")
        print("add a ticket under .scratch/testability/ or a check.")
        return 0

    print("\nrunning %d of %d suites:" % (len(order), len(rules)))
    sys.stdout.flush()
    result = subprocess.run(["make", "-j%d" % JOBS, "--output-sync=target",
                             *order], cwd=ROOT)
    skipped = len(rules) - len(order)
    print("\n%d suites not run. `make check` is the gate, and the pre-push "
          "hook runs it." % skipped)
    return result.returncode


if __name__ == "__main__":
    sys.exit(main(sys.argv))
