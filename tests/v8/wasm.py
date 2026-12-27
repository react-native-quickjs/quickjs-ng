#!/usr/bin/env python3
"""Runs V8's WebAssembly tests: the functions interpreted, compiled, by turns, and compiled ahead of time.

    wasm.py SHELL V8 [--spec DIR] [--js DIR] [--wasmc CMD] [--dir DIR] [--jobs N] [--only TEXT] [--modes a,b] [--limit SECONDS] [--part I/N] [--under CMD]

SHELL is shell.c linked with an engine built with QJS_WASM, QJS_JIT_DEBUG and QJS_ENV_VARS (without that all ways are the same one), and with -Wl,-z,dynamic-undefined-weak, so that a library loaded before
it can bring code compiled ahead of time. V8 is a checkout with test/mjsunit; --spec and --js are the folders `tests` of its two archives
wasm-spec-tests and wasm-js, unpacked. --wasmc is jit/wasmc.c, with --guard for an engine with guard pages. All programs are data here: nothing is run
from inside their folders. Without --wasmc nothing is compiled ahead of time.

What a test prints in the interpreter is what the other ways are compared with. DIR gets results.json, the outputs of what differs or crashes, and
reasons.txt: the tests that fail when interpreted, by the reason."""
import argparse, collections, json, os, re, shutil, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor
import run as R

HERE = R.HERE
MODES = {"jit": {"QJS_WASM_LAZY": "1"}, "turns": {"QJS_WASM_LAZY": "3"}, "ahead": {}}
INTERP = {"QJS_WASM_LAZY": "2"}

# What V8 switches on for a test, and what the engine would need for it.
FEATURES = [
    ("wasm-shared", "shared-everything threads"), ("wasm-custom-descriptors", "custom descriptors"), ("wasm-wasmfx", "stack switching"),
    ("wasm-stringref", "stringref"), ("wasm-fp16", "half precision floats"), ("wasm-wide-arithmetic", "wide arithmetic"),
    ("wasm-imported-strings-utf8", "UTF-8 string builtins"), ("wasm-memory-control", "memory control"), ("wasm-compilation-hints", "compilation hints"),
    ("js-source-phase-imports", "import source"), ("wasm-acquire-release", "acquire and release atomics"), ("wasm-js-interop", "custom descriptors"),
    ("experimental-wasm-jspi", "promise integration"), ("wasm-growable-stacks", "promise integration"), ("wasm-merged-descriptors", "custom descriptors"),
]
PATHS = [("proposals/custom-descriptors", "custom descriptors"), ("proposals/stack-switching", "stack switching"), ("proposals/wide-arithmetic", "wide arithmetic"),
         ("proposals/js-promise-integration", "promise integration"), ("jspi", "promise integration"), ("stringref", "stringref"), ("wasmfx", "stack switching"),
         ("proposals/threads", "threads"), ("atomics", "threads"), ("shared-memory", "threads"), ("futex", "threads"), ("fast-api", "d8's own API"),
         ("esm-integration", "modules as imports")]
# What the text of a failure says.
WORDS = [
    (r"threads are not supported|shared mem", "feature", "threads"), (r"wasm:js-string|String constant", "feature", "string builtins"),
    (r"serializeModule|profiler|getThis|getPosition|async_hooks|ShadowRealm", "V8", "d8: its own objects"),
    (r"known to V8 only|cannot convert symbol", "V8", "V8's natives"),
]
# What the line of the test that fails is about: (in the line, kind, reason).
LINES = [
    (r"new Worker", "V8", "d8: Worker"), (r"d8\.|console\.profile", "V8", "d8: its own objects"), (r"toResizableBuffer|ViaWasm|toFixedLengthBuffer", "feature", "resizable buffers of memories"),
    (r"promising|Suspending", "feature", "promise integration"), (r"Streaming", "V8", "streaming without a host"), (r"\.stack\b", "V8", "V8's form of stack traces"),
    (r"%\w+\(", "V8", "V8's natives"), (r"importedStringConstants|builtins", "feature", "string builtins"),
]
SHELL = [(r"Worker is not defined|Worker", "d8: Worker"), (r"d8\.|FastCAPI|serializeModule|profiler|testRunner|createExternalizable", "d8: its own objects"),
         (r"no Realm\.", "d8: realms"), (r"SharedArrayBuffer|shared memor", "threads")]

def reason(name, text, why, out):
    """Why a test fails in the interpreter: (kind, reason). Kind `look` is for a person to read."""
    if why in ("crash", "time limit", "over the memory limit"):
        return why, why
    flags = re.findall(r"--([-\w]+)", " ".join(re.findall(r"^// (?:Flags|Environment Variables): *(.*)$", text, re.M)))
    for f, feature in FEATURES:
        if f in flags:
            return "feature", feature
    for p, feature in PATHS:
        if p in name:
            return "feature", feature
    for pat, what in SHELL:
        if re.search(pat, why):
            return "V8", what
    if re.search(r"no file|could not load module", why):
        return "V8", "files that are not there"
    for pat, kind, what in WORDS:
        if re.search(pat, why):
            return kind, what
    at = re.findall(re.escape(os.path.basename(name)) + r":(\d+)", out)
    for n in at:
        line = text.split("\n")[int(n) - 1] if int(n) <= text.count("\n") + 1 else ""
        for pat, kind, what in LINES:
            if re.search(pat, line):
                return kind, what
    if "GetWasmExceptionTagId" in text or "exceptions-utils" in text:
        return "V8", "V8's natives"
    return "look", why

def ahead(a, cmd, base):
    """The library with the code of the modules the test uses: (path or None, what went wrong or None)."""
    work = base + ".mods"
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    try:
        R.run(cmd, {**INTERP, "SHELL_MODULES": work}, a.limit)
        mods = sorted((f for f in os.listdir(work) if f.endswith(".wasm")), key=lambda f: int(f[:-5]))
        if not mods:
            return None, None
        asm, lib = work + "/unit.S", base + ".so"
        r = R.run([*a.wasmc.split(), "-o", asm, *(os.path.join(work, m) for m in mods)], {}, 120)
        if r[0] != 0:
            keep = base + ".refused"
            shutil.rmtree(keep, ignore_errors=True)
            shutil.copytree(work, keep)
            return None, "the compiler: " + (r[2].decode("latin1").strip().split("\n") or [""])[-1][-120:]
        r = R.run(["clang", "-shared", "-nostdlib", "-o", lib, asm], {}, 120)
        return (lib, None) if r[0] == 0 else (None, "the assembler: " + r[2].decode("latin1")[:120])
    finally:
        shutil.rmtree(work, ignore_errors=True)

def one(a, t):
    name, files = t
    text = open(files[-2] if name.startswith("js/") else files[-1], encoding="latin1").read()
    lib = [os.path.join(HERE, "d8.js"), os.path.join(a.v8, "test/mjsunit/mjsunit.js"), os.path.join(HERE, "after.js"), os.path.join(HERE, "wasm-after.js")]
    cmd = [a.shell, a.v8, *lib, *files]
    base = os.path.join(a.dir, name.replace("/", "_"))
    off = R.run(cmd, INTERP, a.limit)
    why = "ok" if off[0] == 0 else R.cause(off)
    res = {"interp": why, "bad": {}}
    if why != "ok" and not R.crashed(off) and R.matches(name, a.reasons):
        res["kind"], res["reason"] = "read", a.reasons[next(p for p in a.reasons if R.matches(name, {p}))]
    elif why != "ok":
        res["kind"], res["reason"] = reason(name, text, why, (off[1] + off[2]).decode("latin1"))
        open(base + ".interp", "wb").write(off[1][-20000:] + b"\n--stderr--\n" + off[2][-6000:])
    if R.crashed(off):
        res["bad"]["interp"] = "crash"
        return name, res
    if off[0] == "time" or R.too_big(off):
        return name, res
    for mode in a.modes:
        env = MODES[mode]
        if mode == "ahead":
            if not a.wasmc:
                continue
            so, err = ahead(a, cmd, base)
            if err:
                res["bad"][mode] = err
            if not so:
                continue
            env = {"SHELL_UNIT": "1", "LD_PRELOAD": so}
        got = R.run(cmd, env, a.limit * 2)
        if mode == "ahead":
            os.remove(so)
            if b"wasm unit 1" in got[2]:
                res["ahead"] = True
            elif not R.crashed(got) and b"wasm unit" in got[2]:
                res["bad"][mode] = "the code was not taken"
                continue
        if R.crashed(got) or got[:2] != off[:2]:
            if not R.crashed(got) and R.run(cmd, INTERP, a.limit)[:2] != off[:2]:
                res["note"] = "differs by itself"
                break
            res["bad"][mode] = R.cause(got) if got[0] != off[0] or R.crashed(got) else "other output"
            open(base + ".interp", "wb").write(off[1][-200000:] + b"\n--stderr--\n" + off[2][-6000:])
            open(f"{base}.{mode}", "wb").write(got[1][-200000:] + b"\n--stderr--\n" + got[2][-6000:])
    return name, res

def tests_of(a):
    out = []
    root = os.path.join(a.v8, "test/mjsunit")
    helpers = {"wasm/exceptions-utils.js", "wasm/gc-js-interop-helpers.js", "wasm/gc-js-interop-export.mjs", "wasm/prototype-setup-builder.js",
               "wasm/wasm-module-builder.js", "wasm/user-properties-common.js"}
    for sub in ("wasm", "regress/wasm"):
        for d, _, fs in os.walk(os.path.join(root, sub)):
            for f in fs:
                n = os.path.relpath(os.path.join(d, f), root)
                if f.endswith((".js", ".mjs")) and n not in helpers and "skip" not in f:
                    text = open(os.path.join(d, f), encoding="latin1").read()
                    m = re.search(r"^// Files: (.*)$", text, re.M)
                    out.append(("mjsunit/" + n, [os.path.join(a.v8, x) for x in (m.group(1).split() if m else [])] + [os.path.join(d, f)]))
    if a.spec:
        for d, _, fs in os.walk(a.spec):
            out += [("spec/" + os.path.relpath(os.path.join(d, f), a.spec), [os.path.join(d, f)]) for f in fs if f.endswith(".js")]
    if a.js:
        w = os.path.join(a.v8, "test/wasm-js")
        for d, _, fs in os.walk(a.js):
            for f in fs:
                if not f.endswith(".any.js"):
                    continue
                n = os.path.relpath(os.path.join(d, f), a.js)
                files = [os.path.join(w, x) for x in ("third_party/testharness.js", "testharness-additions.js", "report.js")]
                for s in re.findall(r"META:\s*script=(\S+)", open(os.path.join(d, f), encoding="latin1").read()):
                    p = n.split("/")
                    sub = p[:2] if p[0] == "proposals" else ["wpt"] if p[0] == "wpt" else []
                    files.append(os.path.join(a.js, *sub, s[len("/wasm/jsapi/"):]) if s.startswith("/wasm/jsapi/") else os.path.join(d, s))
                out.append(("js/" + n, files + [os.path.join(d, f), os.path.join(w, "after.js")]))
    return sorted(out)

def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("shell"); p.add_argument("v8"); p.add_argument("--spec"); p.add_argument("--js"); p.add_argument("--wasmc", default="")
    p.add_argument("--dir", default="v8-wasm-out"); p.add_argument("--jobs", type=int, default=3); p.add_argument("--only", default="")
    p.add_argument("--modes", default="jit,turns,ahead"); p.add_argument("--limit", type=float, default=30); p.add_argument("--part", default="0/1")
    p.add_argument("--under", help="a command that runs another one with a limit on its memory; it is given the test's command line")
    p.add_argument("--list", help="a file with the names of the tests to run")
    a = p.parse_args()
    R.LIMIT[:] = [a.under] if a.under else []
    a.modes = a.modes.split(",")
    for k in ("v8", "shell", "spec", "js", "dir"):
        if getattr(a, k):
            setattr(a, k, os.path.abspath(getattr(a, k)))
    os.makedirs(a.dir, exist_ok=True)
    tests = [t for t in tests_of(a) if a.only in t[0]]
    if a.list:
        want = {l.split()[0] for l in open(a.list) if l.strip()}
        tests = [t for t in tests if t[0] in want]
    i, n = map(int, a.part.split("/"))
    tests = tests[i::n]
    known = R.names("wasm-known.txt")
    a.reasons = dict(l.strip().split(None, 1) for l in open(os.path.join(HERE, "wasm-reasons.txt")) if l.strip() and l[0] != "#")
    t0 = time.time(); results = {}
    with ThreadPoolExecutor(a.jobs) as ex:
        for name, res in ex.map(lambda t: one(a, t), tests):
            results[name] = res
            if res["bad"] and not R.matches(name, known):
                print(f"DIFFERS {name}  interpreted: {res['interp']}  {res['bad']}", flush=True)
    json.dump(results, open(os.path.join(a.dir, "results.json"), "w"), indent=1)
    new = [n for n, r in results.items() if r["bad"] and not R.matches(n, known)]
    kinds = collections.defaultdict(list)
    for n, r in results.items():
        if r["interp"] != "ok":
            kinds[r["kind"], r["reason"]].append(n)
    with open(os.path.join(a.dir, "reasons.txt"), "w") as f:
        for (k, why), v in sorted(kinds.items(), key=lambda x: (x[0][0], -len(x[1]))):
            f.write(f"{len(v):5} {k:8} {why} | {' '.join(v[:6])}\n")
    crash = sum("crash" in r["bad"].values() for r in results.values())
    by = collections.Counter(k for (k, _), v in kinds.items() for _ in v)
    print(f"{len(results)} run in {time.time() - t0:.0f} s, {sum(r['interp'] == 'ok' for r in results.values())} pass interpreted, {crash} crash, "
          f"{len(new)} crash or differ, {sum('ahead' in r for r in results.values())} ran code from ahead of time; the others: {dict(by)}")
    return len(new) != 0

if __name__ == "__main__":
    sys.exit(main())
