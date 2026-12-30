#!/usr/bin/env python3
"""Runs the tests in V8's repository with the JIT off and in several of its modes. What counts is a difference between the modes or a crash.

    run.py SHELL V8 [--dir DIR] [--jobs N] [--only TEXT] [--modes a,b] [--list FILE] [--limit SECONDS] [--part I/N] [--under CMD]
                 [--suite mjsunit|webkit|mozilla] [--data DIR]

SHELL is shell.c linked with an engine built with QJS_JIT_DEBUG, V8 a checkout of github.com/v8/v8 that has test/SUITE (its programs are data here:
nothing is run from inside it). DIR gets results.json and the outputs of what differs. known.txt names tests that differ for a reason that is no fault,
skip.txt those that cannot say anything about this engine, reasons.txt those that fail without the JIT, too, for a reason somebody has read;
unread.txt in DIR lists the failures that it does not name. Ends with 1 if a test differs that known.txt does not name.
In known.txt and skip.txt a test of another suite than mjsunit has the suite's name in front.
webkit: DIR also gets expected.txt, the tests whose output without the JIT is not the one V8 expects, by reason.
mozilla: --data is the directory with the tests, which V8's repository does not hold; expected.txt names the tests that say FAILED."""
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

def full(a, t):
    return t if a.suite == "mjsunit" else f"{a.suite}/{t}"

def matches(name, patterns):
    return any(fnmatch.fnmatchcase(name, p) for p in patterns)

TIMES = re.compile(rb"Elapsed time: \d+ seconds")       # some tests print how long they took
LIMIT = []      # what a test is started with, so that one that grows without end is stopped alone

def run(cmd, env, limit):
    env = {"PATH": "/usr/bin:/bin", "ASAN_OPTIONS": "detect_leaks=0:abort_on_error=0:exitcode=99", "UBSAN_OPTIONS": "print_stacktrace=0", **env}
    try:
        r = subprocess.run([*LIMIT, "/usr/bin/env", "-i", *(f"{k}={v}" for k, v in env.items()), *cmd], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=limit)
        return r.returncode, TIMES.sub(b"Elapsed time", r.stdout), r.stderr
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

MOZILLA_DIRS = ["ecma", "ecma_2", "ecma_3", "js1_1", "js1_2", "js1_3", "js1_4", "js1_5"]       # the ones V8 runs
MOZILLA_FRAME = {"browser.js", "shell.js", "jsref.js", "template.js"}

def command(a, name):
    path = os.path.join(a.root, name)
    m = re.findall(r"^//\s+Files: (.*)$", open(path, encoding="latin1").read(), re.M)
    more = [os.path.join(a.v8, f) for l in m for f in l.split()]
    if a.suite == "webkit":
        lib = os.path.join(a.root, "resources")
        files = [*more, os.path.join(lib, "standalone-pre.js"), path, os.path.join(lib, "standalone-post.js")]
    elif a.suite == "mozilla":
        parts = name.split("/")
        shells = [os.path.join(a.root, *parts[:i], "shell.js") for i in range(len(parts))]
        files = [os.path.join(a.v8, "test/mozilla/mozilla-shell-emulation.js"), *filter(os.path.exists, shells), path]
    else:
        files = [os.path.join(a.root, "mjsunit.js"), os.path.join(HERE, "after.js"), *more, path]
    return [a.shell, a.v8, os.path.join(HERE, "d8.js"), *files]

def wishes(a, name):
    """What the test asks of the shell: the environment, and whether it has to fail."""
    text = open(os.path.join(a.root, name), encoding="latin1").read()
    flags = " ".join(re.findall(r"^// Flags: (.*)$", text, re.M)).split()
    env = dict(w.split("=", 1) for l in re.findall(r"^// Environment Variables: (.*)$", text, re.M) for w in l.split() if re.fullmatch(r"(TZ|LC_ALL)=[\w/.+-]*", w))
    if "--ignore-unhandled-promises" in flags:
        env["SHELL_REJECTIONS"] = "1"
    return env, "--throws" in flags

def lines(b):
    return [l.rstrip() for l in b.decode("utf-8", "replace").split("\n") if l.strip()]

def unexpected(a, name, off):
    """Why the output without the JIT is not the expected one, or None."""
    if a.suite == "mozilla":
        if name.endswith("-n.js"):      # it has to fail
            return "no error" if off[0] == 0 and b"FAILED!" not in off[1] else None
        return cause(off) if off[0] != 0 else "FAILED" if b"FAILED!" in off[1] else None
    file = os.path.join(a.root, os.path.splitext(name)[0] + "-expected.txt")
    if a.suite != "webkit" or not os.path.exists(file):
        return None
    want = [l for l in lines(open(file, "rb").read()) if not l.startswith("#")]
    got = lines(off[1])
    if got == want:
        return None
    if off[0] != 0:
        return cause(off)
    if len(got) != len(want):
        return "other number of lines"
    pairs = [(g, w) for g, w in zip(got, want) if g != w]
    text = re.compile(r"\b(\w*Error)\b.*")
    if all(text.sub(r"\1", g) == text.sub(r"\1", w) for g, w in pairs):
        return "only the text of errors"
    if any(g.startswith("FAIL") and not w.startswith("FAIL") for g, w in pairs):
        return "fails where V8 passes"
    return "passes where V8 fails" if any(w.startswith("FAIL") and not g.startswith("FAIL") for g, w in pairs) else "other text"

def one(a, name):
    cmd = command(a, name)
    env, throws = wishes(a, name)
    off = run(cmd, {**env, **NO_JIT}, a.limit)
    good = off[0] == 1 and b"Uncaught" in off[1] if throws else off[0] == 0
    res = {"off": "ok" if good else "no error" if off[0] == 0 else cause(off), "bad": {}}
    if not good and matches(full(a, name), a.reasons):
        res["reason"] = True
    if off[0] != "time" and not too_big(off) and not crashed(off):
        why = unexpected(a, name, off)
        if why:
            res["unexpected"] = why
            open(os.path.join(a.dir, name.replace("/", "_") + ".off"), "wb").write(off[1])
    if off[0] == "time" or too_big(off):
        return name, res
    if crashed(off):
        res["bad"]["off"] = "crash"
        res["err"] = off[2][-3000:].decode("latin1")
        return name, res
    for mode in a.modes:
        got = run(cmd, {**env, **MODES[mode]}, a.limit * 4)
        if crashed(got) or got[:2] != off[:2]:
            if not crashed(got) and run(cmd, {**env, **NO_JIT}, a.limit)[:2] != off[:2]:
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
    p.add_argument("--suite", default="mjsunit", choices=["mjsunit", "webkit", "mozilla"]); p.add_argument("--data")
    a = p.parse_args()
    LIMIT[:] = [a.under] if a.under else []
    a.modes = a.modes.split(","); a.v8 = os.path.abspath(a.v8); a.shell = os.path.abspath(a.shell)
    os.makedirs(a.dir, exist_ok=True)
    if a.suite == "mozilla" and not a.data:
        p.error("mozilla needs --data")
    root = a.root = os.path.abspath(a.data) if a.suite == "mozilla" else os.path.join(a.v8, "test", a.suite)
    if a.list:
        tests = [l.split()[0] for l in open(a.list) if l.strip()]
    else:
        tests = sorted(os.path.relpath(os.path.join(d, f), root) for d, _, fs in os.walk(root) for f in fs if f.endswith((".js", ".mjs")))
    if a.suite == "webkit":
        tests = [t for t in tests if not t.startswith("resources/")]
    elif a.suite == "mozilla":
        tests = [t for t in tests if t.split("/")[0] in MOZILLA_DIRS and os.path.basename(t) not in MOZILLA_FRAME]
    skip, known = names("skip.txt"), names("known.txt")
    a.reasons = [l.split()[0] for l in names("reasons.txt")]
    left_out = [t for t in tests if matches(full(a, t), skip)]
    tests = [t for t in tests if a.only in t and not matches(full(a, t), skip)]
    i, n = map(int, a.part.split("/"))
    tests = tests[i::n]
    t0 = time.time(); results = {}
    with ThreadPoolExecutor(a.jobs) as ex:
        for name, res in ex.map(lambda t: one(a, t), tests):
            results[name] = res
            if res["bad"] and not matches(full(a, name), known):
                print(f"DIFFERS {name}  off: {res['off']}  {res['bad']}", flush=True)
    json.dump(results, open(os.path.join(a.dir, "results.json"), "w"), indent=1)
    new = [n for n, r in results.items() if r["bad"] and not matches(full(a, n), known)]
    unread = [n for n, r in results.items() if r["off"] != "ok" and "reason" not in r]
    count = collections.Counter(r["off"] for r in results.values())
    print(f"{len(results)} run in {time.time() - t0:.0f} s, {len(left_out)} left out, {len(new)} differ, {count['ok']} pass without the JIT, {len(unread)} of the others are not in reasons.txt")
    open(os.path.join(a.dir, "unread.txt"), "w").write("".join(f"{n}  {results[n]['off']}\n" for n in unread))
    open(os.path.join(a.dir, "fails.txt"), "w").write("".join(f"{n:6} {c}\n" for c, n in count.most_common() if c != "ok"))
    if a.suite != "mjsunit":
        other = collections.defaultdict(list)
        for n, r in results.items():
            if "unexpected" in r:
                other[r["unexpected"]].append(n)
        other = sorted(other.items(), key=lambda x: -len(x[1]))
        with open(os.path.join(a.dir, "expected.txt"), "w") as f:
            for why, l in other:
                f.write(f"{len(l)} {why}\n" + "".join(f"    {n}\n" for n in l))
        print("without the JIT not as expected:", ", ".join(f"{len(l)} {why}" for why, l in other) or "none")
    return len(new) != 0

if __name__ == "__main__":
    sys.exit(main())
