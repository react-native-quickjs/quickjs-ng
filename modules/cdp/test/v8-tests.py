#!/usr/bin/env python3
# Copyright (c) Ammar Ahmed.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.
"""Runs V8's tests of its inspector with our agent and compares the output.

  v8-tests.py --v8 CHECKOUT --test PROGRAM [-j N] [--out DIR] [--known FILE] [--memory MB] [NAME...]

CHECKOUT is a clone of V8 with test/inspector. A NAME is a part of a test's
path. The tests that are known to fail are in v8-known-failures.txt: with that
list the result is an error if others fail, or if one of them passes.
"""

import argparse
import collections
import concurrent.futures
import os
import re
import shlex
import subprocess
import sys

HELPERS = {"protocol-test.js", "wasm-inspector-test.js",
           "private-class-member-inspector-test.js"}


# As V8's own runner compares: without the space around the lines and without empty ones, and without what a device or a tool adds.
IGNORED = (b"==", b"**", b"ANDROID", b"###", b"WARNING: linker:", b"V8 is running with", b"Warning: unknown flag")


def lines_of(text, ignored):
    lines = (line.strip() for line in text.split(b"\n"))
    return [line for line in lines if line and not line.startswith(ignored)]


def find_tests(base):
    tests = []
    for folder, folders, files in os.walk(base):
        folders[:] = sorted(f for f in folders if f != "resources")
        for f in sorted(files):
            path = os.path.relpath(os.path.join(folder, f), base)
            if f.endswith(".js") and f not in HELPERS:
                tests.append(path[:-3])
    return tests


def flags_of(text):
    words = shlex.split(" ".join(re.findall(r"^// Flags:(.*)$", text, re.M)))
    return [w for i, w in enumerate(words)
            if w.startswith("--") or i and words[i - 1] == "--embed"]


# These make a string as long as V8 allows, of 512 MB: they get the memory for it, and run one at a time.
LARGE = "%StringMaxLength"


def is_large(args, name):
    with open(os.path.join(args.v8, "test", "inspector", name + ".js"), encoding="utf-8", errors="replace") as f:
        return LARGE in f.read()


def run(args, name):
    base = os.path.join(args.v8, "test", "inspector")
    with open(os.path.join(base, name + ".js"), encoding="utf-8", errors="replace") as f:
        text = f.read()
    flags = flags_of(text) + (["--memory=%d" % args.memory] if LARGE in text else [])
    with open(os.path.join(base, name + "-expected.txt"), "rb") as f:
        expected = f.read()
    command = [args.test, "--root", args.v8, *flags,
               os.path.join(base, "protocol-test.js"),
               os.path.join(base, name + ".js")]
    timed_out = False
    try:
        r = subprocess.run(command, stdin=subprocess.DEVNULL, capture_output=True,
                           timeout=args.timeout, cwd=args.v8)
        out, err, code = r.stdout, r.stderr, r.returncode
    except subprocess.TimeoutExpired as e:
        timed_out, out, err, code = True, e.stdout or b"", e.stderr or b"", 0
    same = lines_of(out, IGNORED) == lines_of(expected, ())
    result = "pass"
    if code:
        result = "crash" if code < 0 or b"Sanitizer" in err else "error"
    elif timed_out:
        result = "timeout"
    elif not same:
        result = "differs"
    if args.out:
        path = os.path.join(args.out, name.replace("/", "__"))
        with open(path + ".out", "wb") as f:
            f.write(out)
        if err:
            with open(path + ".err", "wb") as f:
                f.write(err)
    return name, result


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--v8", required=True)
    p.add_argument("--test", required=True)
    p.add_argument("-j", type=int, default=4)
    p.add_argument("--timeout", type=float, default=20)
    p.add_argument("--memory", type=int, default=2400, help="MB for a test with a string of 512 MB")
    p.add_argument("--out")
    p.add_argument("--known")
    p.add_argument("names", nargs="*")
    args = p.parse_args()
    args.v8, args.test = os.path.abspath(args.v8), os.path.abspath(args.test)
    if args.out:
        os.makedirs(args.out, exist_ok=True)
    tests = [t for t in find_tests(os.path.join(args.v8, "test", "inspector"))
             if not args.names or any(n in t for n in args.names)]
    known = set()
    if args.known:
        with open(args.known, encoding="utf-8") as f:
            known = {line.split("#")[0].strip() for line in f} - {""}
    with concurrent.futures.ThreadPoolExecutor(args.j) as pool:
        results = dict(pool.map(lambda t: run(args, t), [t for t in tests if not is_large(args, t)]))
    results.update(run(args, t) for t in tests if is_large(args, t))
    groups = collections.defaultdict(collections.Counter)
    for name, result in results.items():
        groups[name.split("/")[0] if "/" in name else "."][result] += 1
    if args.out:
        with open(os.path.join(args.out, "results.txt"), "w", encoding="utf-8") as f:
            f.writelines("%s %s\n" % (r, n) for n, r in sorted(results.items()))
    for group, counts in sorted(groups.items()):
        print("%-16s %4d of %4d  %s" % (group, counts["pass"], sum(counts.values()), " ".join(
            "%s=%d" % kv for kv in sorted(counts.items()) if kv[0] != "pass")))
    passed = sum(r == "pass" for r in results.values())
    print("%d of %d pass" % (passed, len(results)))
    failed = {n for n, r in results.items() if r != "pass"}
    if not args.known:
        return 1 if failed else 0
    new, fixed = sorted(failed - known), sorted((known & set(results)) - failed)
    for n in new:
        print("NEW FAILURE:", n, results[n])
    for n in fixed:
        print("PASSES, take it off the list:", n)
    return 1 if new or fixed else 0


if __name__ == "__main__":
    sys.exit(main())
