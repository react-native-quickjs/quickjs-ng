#!/usr/bin/env python3
"""Generated programs, run by the interpreter and by the JIT in several settings; every difference is a bug.

    fuzz.py QJS GENERATOR FROM TO [--dir DIR] [--jobs N]

GENERATOR is a program for node that is called with a seed and the name of the file to write (tools/fuzz/gen-vm.mjs of
react-native-quickjs). The programs that failed stay in DIR as SEED.js, with the settings of the first difference printed.
QJS_JIT_TICK makes functions compile after a few calls, so a short program tests a lot of compiled code."""
import argparse, os, random, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

def run(qjs, path, env, limit=20):
    try:
        r = subprocess.run([qjs, path], env={**os.environ, **env}, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=limit)
        return r.returncode, r.stdout
    except subprocess.TimeoutExpired:
        return "time", b""

def one(a, seed):
    path = os.path.join(a.dir, f"{seed}.js")
    subprocess.run(["node", a.generator, str(seed), path], check=True, stdout=subprocess.DEVNULL)
    want = run(a.qjs, path, {"QJS_JIT_MODE": "off"})
    if want[0] == "time":
        os.unlink(path)
        return seed, "slow"
    r = random.Random(seed)
    tick = lambda: str(r.choice([5, 7, 20, 60, 200]))
    modes = [{"QJS_JIT_SYNC": "1", "QJS_JIT_VERIFY": "1", "QJS_JIT_TICK": tick()},
             {"QJS_JIT_SYNC": "1", "QJS_JIT_TICK": tick(), "QJS_JIT_EXIT_EVERY": str(r.choice([3, 11, 53, 211]))},
             {"QJS_JIT_SYNC": "0", "QJS_JIT_TICK": tick()}]
    prof = os.path.join(a.dir, f"{seed}.prof")
    if seed % 3 == 0:       # recorded once, then compiled from what was recorded
        modes += [{"QJS_JIT_SYNC": "1", "QJS_JIT_RECORD": prof}, {"QJS_JIT_SYNC": "1", "QJS_JIT_PROFILE": prof, "QJS_JIT_VERIFY": "1"},
                  {"QJS_JIT_SYNC": "0", "QJS_JIT_PROFILE": prof}]
    if seed % 3:            # one run compiles for later ones at its end; those have no compiler, or have it beside the file
        t = tick()
        modes += [{"QJS_JIT_SYNC": "1", "QJS_JIT_TICK": t, "QJS_JIT_KEEP": prof},
                  {"QJS_JIT_SYNC": "1", "QJS_JIT_TICK": t, "QJS_JIT_KEPT": prof, "QJS_JIT_KEPT_ONLY": "1"},
                  {"QJS_JIT_SYNC": "1", "QJS_JIT_KEPT": prof, "QJS_JIT_KEPT_ONLY": "1", "QJS_JIT_EXIT_EVERY": str(r.choice([3, 11, 53]))},
                  {"QJS_JIT_SYNC": "0", "QJS_JIT_TICK": t, "QJS_JIT_KEPT": prof}]
    if seed % 3 == 2:       # what a run without the compiler finds out goes into the next file
        les = prof + ".les"
        modes += [{"QJS_JIT_TICK": t, "QJS_JIT_KEPT": prof, "QJS_JIT_KEPT_ONLY": "1", "QJS_JIT_LESSONS": les, "QJS_JIT_EXIT_EVERY": "7"},
                  {"QJS_JIT_TICK": t, "QJS_JIT_KEEP": prof, "QJS_JIT_LESSONS": les},
                  {"QJS_JIT_TICK": t, "QJS_JIT_KEPT": prof, "QJS_JIT_KEPT_ONLY": "1"}]
    for env in modes:
        got = run(a.qjs, path, env, 60)
        if got != want:
            at = next((i for i, (x, y) in enumerate(zip(want[1].split(b"\n"), got[1].split(b"\n"))) if x != y), -1)
            line = lambda o: o[1].split(b"\n")[at][:150].decode("latin1") if at >= 0 else ""
            return seed, f"{' '.join(k + '=' + v for k, v in env.items())} {path}: exit {got[0]} for {want[0]}; line {at + 1}: {line(want)} | {line(got)}"
    os.unlink(path)
    for f in (prof, prof + ".les"):
        if os.path.exists(f):
            os.unlink(f)
    return seed, None

def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("qjs"); p.add_argument("generator"); p.add_argument("first", type=int); p.add_argument("last", type=int)
    p.add_argument("--dir", default="fuzz-out"); p.add_argument("--jobs", type=int, default=3)
    a = p.parse_args()
    os.makedirs(a.dir, exist_ok=True)
    bad = slow = 0
    with ThreadPoolExecutor(a.jobs) as ex:
        for seed, what in ex.map(lambda s: one(a, s), range(a.first, a.last)):
            slow += what == "slow"
            if what and what != "slow":
                bad += 1
                print(seed, what, flush=True)
    print(f"{a.last - a.first} programs, {bad} differ, {slow} too slow for the interpreter")
    return bad != 0

sys.exit(main())
