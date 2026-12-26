#!/usr/bin/env python3
"""Runs V8's mjsunit tests with the JIT off and in several of its modes. What counts is a difference between the modes or a crash.

    run.py SHELL V8 [--dir DIR] [--jobs N] [--only TEXT] [--modes a,b] [--list FILE] [--limit SECONDS] [--part I/N] [--under CMD]

SHELL is shell.c linked with an engine built with QJS_JIT_DEBUG, V8 a checkout of github.com/v8/v8 that has test/mjsunit (its programs are data here:
nothing is run from inside it). DIR gets results.json and the outputs of what differs. known.txt names tests that differ for a reason that is no fault,
skip.txt those that cannot say anything about this engine. Ends with 1 if a test differs that known.txt does not name."""
import argparse, collections, fnmatch, json, os, re, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
MODES = {
    "sync": {"QJS_JIT_SYNC": "1", "QJS_JIT_VERIFY": "1"},
    "exits": {"QJS_JIT_SYNC": "1", "QJS_JIT_EXIT_EVERY": "5"},
    "base": {"QJS_JIT_MODE": "base"},
    "hard": {"QJS_JIT_SYNC": "1", "QJS_JIT_VERIFY": "1", "QJS_JIT_EXIT_EVERY": "3", "QJS_JIT_TICK": "1"},
    "tick": {"QJS_JIT_SYNC": "1", "QJS_JIT_TICK": "7"},
}
NO_JIT = {"QJS_JIT_MODE": "off", "QJS_JIT_SYNC": "1"}

def names(file):
    out = []
    path = os.path.join(HERE, file)
    for line in open(path) if os.path.exists(path) else []:
        line = line.split("#")[0].strip()
        if line:
            out.append(line)
    return out

def matches(name, patterns):
    return any(fnmatch.fnmatchcase(name, p) for p in patterns)

LIMIT = []      # what a test is started with, so that one that grows without end is stopped alone

def run(cmd, env, limit):
    env = {"PATH": "/usr/bin:/bin", "ASAN_OPTIONS": "detect_leaks=0:abort_on_error=0:exitcode=99", "UBSAN_OPTIONS": "print_stacktrace=0", **env}
    try:
        r = subprocess.run([*LIMIT, "/usr/bin/env", "-i", *(f"{k}={v}" for k, v in env.items()), *cmd], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=limit)
        return r.returncode, r.stdout, r.stderr
    except subprocess.TimeoutExpired as e:
        return "time", e.stdout or b"", b""

def too_big(r):
    return r[0] in (137, -9)

def crashed(r):
    # no stack traces from UBSan: it cannot walk through frames of the JIT, and crashes there itself
    if too_big(r):
        return False
    if r[0] == 99 or (isinstance(r[0], int) and r[0] < 0) or b"AddressSanitizer" in r[2]:
        return True
    return any(b"runtime error:" in l and b"applying zero offset to null pointer" not in l for l in r[2].split(b"\n"))

def cause(r):
    """Why a test fails, in a few words, for grouping."""
    if too_big(r):
        return "over the memory limit"
    if crashed(r):
        return "crash"
    if r[0] == "time":
        return "time limit"
    m = re.search(rb"Uncaught (.*)", r[1])
    return re.sub(r"\s+", " ", m.group(1).decode("latin1"))[:110] if m else f"exit {r[0]}"

def one(a, name):
    root = os.path.join(a.v8, "test/mjsunit")
    path = os.path.join(root, name)
    text = open(path, encoding="latin1").read()
    files = [path]
    m = re.search(r"^// Files: (.*)$", text, re.M)
    if m:
        files = [os.path.join(a.v8, f) for f in m.group(1).split()] + files
    cmd = [a.shell, a.v8, os.path.join(HERE, "d8.js"), os.path.join(root, "mjsunit.js"), os.path.join(HERE, "after.js"), *files]
    off = run(cmd, NO_JIT, a.limit)
    res = {"off": "ok" if off[0] == 0 else cause(off), "bad": {}}
    if off[0] == "time" or too_big(off):
        return name, res
    if crashed(off):
        res["bad"]["off"] = "crash"
        res["err"] = off[2][-3000:].decode("latin1")
        return name, res
    for mode in a.modes:
        got = run(cmd, MODES[mode], a.limit * 4)
        if crashed(got) or got[:2] != off[:2]:
            if not crashed(got) and run(cmd, NO_JIT, a.limit)[:2] != off[:2]:
                res["off"] = "differs by itself"
                break
            res["bad"][mode] = cause(got) if got[0] != off[0] or crashed(got) else "other output"
            base = os.path.join(a.dir, name.replace("/", "_"))
            open(base + ".off", "wb").write(off[1])
            open(f"{base}.{mode}", "wb").write(got[1] + b"\n--stderr--\n" + got[2][-6000:])
    return name, res

def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("shell"); p.add_argument("v8"); p.add_argument("--dir", default="v8-out"); p.add_argument("--jobs", type=int, default=3)
    p.add_argument("--under", help="a command that runs another one with a limit on its memory; it is given the test's command line")
    p.add_argument("--only", default=""); p.add_argument("--modes", default="sync,exits,base"); p.add_argument("--list"); p.add_argument("--part", default="0/1", help="I/N: every Nth test, from the Ith"); p.add_argument("--limit", type=float, default=10)
    a = p.parse_args()
    LIMIT[:] = [a.under] if a.under else []
    a.modes = a.modes.split(","); a.v8 = os.path.abspath(a.v8); a.shell = os.path.abspath(a.shell)
    os.makedirs(a.dir, exist_ok=True)
    root = os.path.join(a.v8, "test/mjsunit")
    if a.list:
        tests = [l.split()[0] for l in open(a.list) if l.strip()]
    else:
        tests = sorted(os.path.relpath(os.path.join(d, f), root) for d, _, fs in os.walk(root) for f in fs if f.endswith((".js", ".mjs")))
    skip, known = names("skip.txt"), names("known.txt")
    left_out = [t for t in tests if matches(t, skip)]
    tests = [t for t in tests if a.only in t and not matches(t, skip)]
    i, n = map(int, a.part.split("/"))
    tests = tests[i::n]
    t0 = time.time(); results = {}
    with ThreadPoolExecutor(a.jobs) as ex:
        for name, res in ex.map(lambda t: one(a, t), tests):
            results[name] = res
            if res["bad"] and not matches(name, known):
                print(f"DIFFERS {name}  off: {res['off']}  {res['bad']}", flush=True)
    json.dump(results, open(os.path.join(a.dir, "results.json"), "w"), indent=1)
    new = [n for n, r in results.items() if r["bad"] and not matches(n, known)]
    count = collections.Counter(r["off"] for r in results.values())
    print(f"{len(results)} run in {time.time() - t0:.0f} s, {len(left_out)} left out, {len(new)} differ, {count['ok']} pass without the JIT")
    open(os.path.join(a.dir, "fails.txt"), "w").write("".join(f"{n:6} {c}\n" for c, n in count.most_common() if c != "ok"))
    return len(new) != 0

if __name__ == "__main__":
    sys.exit(main())
