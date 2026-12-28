#!/usr/bin/env python3
"""Run the checks that cover what changed, and say what was skipped.

The full suite takes the best part of a minute and most of it has nothing to
do with any one change; a single suite takes under a second. Running everything
after every edit is how a fast loop becomes a slow one, so this picks the
suites whose own prerequisites name a file that changed.

The mapping is not maintained here. Every check target in the Makefile already
declares what it is a check *of* -- `check-rds` names rds.c,
`check-gsm-dsp` names gsm_dsp.c -- so that list is read rather than restated,
and a new check is covered the moment it has a rule.

This is not the gate. It reports how many suites it skipped for exactly that
reason: a green tick over three of twenty-eight suites is worth what it says
and no more, and `make check` on push is what covers the rest.
"""

import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def check_rules():
    """{target: [prerequisite paths]} for every check-* rule.

    Asked of make rather than read out of the Makefile: a rule names its files
    through variables, $(wildcard), $(shell) and $(foreach), and one this
    failed to expand was a suite never picked, with nothing to say so.
    """
    env = {k: v for k, v in os.environ.items()
           if k not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL")}
    # -q runs no recipe, and its exit status says only whether `help` is stale.
    database = subprocess.run(["make", "-pq", "help"], cwd=ROOT, env=env,
                              capture_output=True, text=True).stdout
    return {match.group(1): match.group(2).split()
            for match in re.finditer(r"^(check-[a-z0-9-]+):(?!=)(.*)$",
                                     database, re.M)}


def pick(files, rules):
    """The suites that cover these files."""
    # Aggregates are other checks under one name; running them would undo the
    # whole point of picking.
    wanted = {target for target, prereqs in rules.items()
              if not all(q.startswith("check-") for q in prereqs)
              and any(f in prereqs for f in files)}
    # check-pipelines runs the built program over the captures, so it is the
    # one check that any source change can break and no source change names.
    if any(f.startswith("src/") for f in files) and "check-pipelines" in rules:
        wanted.add("check-pipelines")
    return sorted(wanted)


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
        ("scripts/check_touched.py", "check-touched-picks"),
    ]
    rules = check_rules()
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
    check(pick(["README.md"], rules) == [], "a document picks a suite")
    check(not any("$" in q for p in rules.values() for q in p),
          "a prerequisite came back unexpanded")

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
    files = argv[1:] or changed_files()
    if not files:
        print("nothing changed; nothing to check")
        return 0

    rules = {t: p for t, p in check_rules().items()
             if not all(q.startswith("check-") for q in p)}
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
    result = subprocess.run(["make", *order], cwd=ROOT)
    skipped = len(rules) - len(order)
    print("\n%d suites not run. `make check` is the gate, and the pre-push "
          "hook runs it." % skipped)
    return result.returncode


if __name__ == "__main__":
    sys.exit(main(sys.argv))
