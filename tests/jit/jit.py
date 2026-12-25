#!/usr/bin/env python3
"""Run programs under the JIT and look at the code it makes.

    jit.py run FILE...              every mode against the interpreter: same output? instructions executed?
    jit.py callers FILE [--top N]       the same for places in the source: what in the engine they cause
    jit.py list FILE                compiled functions, refusals, and the exits taken, with places in the source
    jit.py show FILE NAME[@pc]      one function: its bytecode with what was seen, the graph, and the machine code beside it
    jit.py helpers FILE [NAME]      which places of the source still call a general helper of the engine
    jit.py perf FILE                where the time goes, by compiled function and engine function
    jit.py cost FILE                instructions by operation of the graph, with what the engine does for it, and by function
    jit.py record FILE OUT          run the program and write a speed profile of it to OUT
    jit.py bisect FILE              the first compiled function that changes what the program prints

Options: --qjs PATH    a build with QJS_JIT_DEBUG (or $QJS)
         --dir PATH    where logs go (default: jit-log beside the binary)
         --args "..."  arguments for the program in place of FILE alone: a benchmark shell with its own options
         --profile F   run the program with this speed profile (all commands; `run` measures the difference it makes)
         --event E     cost: count this event instead, such as cycles:u
         --part P      show: bytecode, graph, asm or all (default)
         --mode M      run: only these modes (off,base,jit,async,exit7,exit101)
         --no-perf     run: compare outputs only
         --bad REGEX   bisect: a run is wrong when it prints this, or ends differently (for programs that print times)

Exit code 1: some mode printed something else than the interpreter.
"""
import argparse, bisect, collections, os, re, shlex, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
MODES = {
    "off": {"QJS_JIT_MODE": "off"},
    "base": {"QJS_JIT_MODE": "base"},
    "jit": {"QJS_JIT_SYNC": "1", "QJS_JIT_VERIFY": "1"},
    "async": {"QJS_JIT_SYNC": "0"},
    "exit7": {"QJS_JIT_SYNC": "1", "QJS_JIT_EXIT_EVERY": "7"},
    "exit101": {"QJS_JIT_SYNC": "1", "QJS_JIT_EXIT_EVERY": "101"},
}


def names(path, prefix, last):
    """Names of the enum constants PREFIX_x of a header, by value; `last` closes the enum."""
    text = re.sub(r"/\*.*?\*/", "", open(os.path.join(ROOT, path)).read(), flags=re.S)
    for m in re.finditer(r"enum\s*\w*\s*\{([^{}]*)\}", text):
        body = m.group(1)
        if not re.search(r"\b%s\b" % last, body):
            continue
        out, at = {}, 0
        for item in body.split(","):
            k = re.match(r"\s*(\w+)\s*(?:=\s*(\w+))?\s*$", item)
            if not k:
                continue
            if k.group(2):
                at = int(k.group(2), 0) if k.group(2)[0].isdigit() else at
            if k.group(1).startswith(prefix):
                out[at] = k.group(1)[len(prefix):]
            at += 1
        return out
    return {}


def command(o, f):
    return [o.qjs] + (shlex.split(o.args) if o.args else [f])


def env_of(extra):
    e = {k: v for k, v in os.environ.items() if not k.startswith("QJS_JIT_") or k.startswith("QJS_JIT_KEPT")}
    e.update(extra)
    return e


def run(o, f, extra, count=False):
    if o.profile and extra.get("QJS_JIT_MODE") != "off":
        extra = dict(extra, QJS_JIT_PROFILE=os.path.abspath(o.profile))
    cmd = command(o, f)
    stat = os.path.join(o.dir, "stat.txt")
    if count:
        cmd = ["perf", "stat", "-x,", "-e", "instructions:u", "-o", stat] + cmd
    try:
        p = subprocess.run(cmd, env=env_of(extra), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=o.timeout)
        rc, out = p.returncode, p.stdout.decode(errors="replace")
    except subprocess.TimeoutExpired as x:
        rc, out = "timeout", (x.stdout or b"").decode(errors="replace")
    n = None
    if count and os.path.exists(stat):
        m = re.search(r"^(\d+),", open(stat).read(), re.M)
        n = int(m.group(1)) if m else None
    return rc, out, n


def cmd_run(o):
    bad = 0
    count = not o.no_perf and shutil.which("perf") is not None
    modes = o.mode.split(",") if o.mode else list(MODES)
    for f in o.file:
        rc0, want, n0 = run(o, f, MODES["off"], count)
        print("%-24s off      %s" % (os.path.basename(f), "%8.1fM instructions" % (n0 / 1e6) if n0 else "rc=%s" % rc0))
        if rc0 != 0:
            print("    the interpreter ends with %s: %s" % (rc0, " | ".join(want.splitlines()[-3:])[:200]))
            bad = 1
        for m in modes:
            if m == "off":
                continue
            rc, got, n = run(o, f, MODES[m], count)
            same = rc == rc0 and got == want
            speed = "%8.1fM instructions, %5.2fx" % (n / 1e6, n0 / n) if n and n0 else ""
            print("%-24s %-8s %s  %s" % ("", m, speed, "ok" if same else "DIFFERS (exit code %s)" % rc))
            if not same:
                bad = 1
                a, b = want.splitlines(), got.splitlines()
                for i in range(max(len(a), len(b))):
                    x, y = a[i] if i < len(a) else "(end)", b[i] if i < len(b) else "(end)"
                    if x != y:
                        print("    line %d: %s\n    instead: %s" % (i + 1, x[:160], y[:160]))
                        break
    return bad


def log(o, f):
    d = os.path.join(o.dir, "log")
    os.makedirs(d, exist_ok=True)
    for x in os.listdir(d):
        if re.match(r"(log|\d+)\.(txt|bin)$", x):
            os.unlink(os.path.join(d, x))
    rc, out, _ = run(o, f, {"QJS_JIT_LOG": d})
    if rc != 0:
        print("(the program ended with %s)" % rc)
    if not os.path.exists(os.path.join(d, "log.txt")):
        sys.exit("no log: %s was not built with QJS_JIT_DEBUG" % o.qjs)
    return d


def read_log(d):
    codes, exits, kills = {}, collections.Counter(), {}
    for line in open(os.path.join(d, "log.txt"), errors="replace"):
        w = line.split()
        if len(w) >= 9 and w[0] in ("code", "refused"):
            codes[int(w[1])] = dict(no=int(w[1]), pc=int(w[2]), framed=w[3] == "1", len=int(w[4]), nfns=int(w[5]), ms=float(w[6]), name=w[7],
                                    at=w[8], why=" ".join(w[9:]) if w[0] == "refused" else None)
        elif w[:1] == ["kill"]:
            kills[int(w[1])] = " ".join(w[2:])
        elif len(w) == 6 and w[0] == "exit":
            exits[tuple(map(int, w[1:]))] += 1
    for n, why in kills.items():
        if n in codes:
            codes[n]['kill'] = why
    return codes, exits


def read_code(d, no):
    """What is known of one compile: functions with instructions, the graph's text, code positions."""
    c = dict(fns=[], graph=[], marks={}, calls={}, exits={}, sites={}, base=0, len=0)
    c["from"] = {}              # node: function and address it was made for
    ops = names("quickjs-regvm.h", "ROP_", "ROP_COUNT")
    for line in open(os.path.join(d, "%d.txt" % no), errors="replace"):
        w = line.split()
        if not w:
            continue
        if w[0] == "fn" and len(w) > 4:
            c["fns"].append(dict(name=w[2], at=w[3], info=" ".join(w[4:]), ins=[]))
        elif w[0] == "i" and c["fns"] and len(w) >= 5:
            c["fns"][-1]["ins"].append((int(w[1]), ops.get(int(w[2]), w[2]), int(w[3]), int(w[4]), " ".join(w[5:])))
        elif w[0] == "ic" and c["fns"]:
            c["fns"][-1].setdefault("ics", []).append(" ".join(w[1:]))
        elif w[0] == "base":
            c["base"], c["len"] = int(w[1], 16), int(w[3])
        elif w[0] == "mark":
            c["marks"].setdefault(int(w[1]), []).append(int(w[2]))
        elif w[0] == "call":
            c["calls"][int(w[1])] = int(w[2])
        elif w[0] == "from":
            c["from"][int(w[1])] = (int(w[2]), int(w[3]))
        elif w[0] == "exitno":
            c["exits"][int(w[1])] = tuple(map(int, w[2:5]))
        elif w[0] == "saved":
            c["saved"] = True               # a piece for a file, not code of this run
        elif w[0] not in ("code", "site"):
            c["graph"].append(line.rstrip("\n"))
    return c


def place(c, fn, pc):
    """Name and source line of an address in one of the functions of a compile."""
    if fn >= len(c["fns"]):
        return "?"
    f = c["fns"][fn]
    for i in f["ins"]:
        if i[0] == pc:
            return "%s:%d %s@%d %s" % (f["at"].rsplit(":", 1)[0].rsplit("/", 1)[-1], i[2], f["name"], pc, i[1])
    return "%s@%d" % (f["name"], pc)


def cmd_list(o):
    d = log(o, o.file[0])
    codes, exits = read_log(d)
    reason = names("quickjs-jit-ir.h", "JX_", "JX_NREASONS")
    by = collections.defaultdict(list)
    for (no, ex, r, fn, pc), n in exits.items():
        by[no].append((n, r, fn, pc))
    print("%5s %-34s %-6s %7s %4s %7s %6s  %s" % ("no", "function", "entry", "bytes", "fns", "ms", "exits", "place"))
    for no, c in sorted(codes.items()):
        if c["why"] is not None:
            continue
        print("%5d %-34s %-6s %7d %4d %7.2f %6d  %s" % (no, c["name"][:34], ("L" if c["framed"] else "") + str(c["pc"]), c["len"], c["nfns"], c["ms"],
                                                   sum(x[0] for x in by[no]), c["at"]) + ("   thrown away: " + c["kill"] if "kill" in c else ""))
        if by[no]:
            code = read_code(d, no)
            for n, r, fn, pc in sorted(by[no], reverse=True)[:6]:
                print("            %6d x %-9s %s" % (n, reason.get(r, r), place(code, fn, pc)))
    bad = [c for c in codes.values() if c["why"] is not None]
    if bad:
        print("\nno code:")
        for c in bad:
            print("%5d %-34s %-6s %-40s %s" % (c["no"], c["name"][:34], ("L" if c["framed"] else "") + str(c["pc"]), c["why"], c["at"]))
    good = [c for c in codes.values() if c["why"] is None]
    print("\n%d compiled, %d bytes, %.2f ms in the compiler; %d refused; %d exits" % (len(good), sum(c["len"] for c in good),
          sum(c["ms"] for c in codes.values()), len(bad), sum(exits.values())))
    return 0


FB = [(1, "ran"), (2, "float"), (4, "overflow"), (8, "nonnum"), (16, "type"), (32, "bounds"), (64, "shape"), (128, "hoist")]


def feedback_names():
    text = open(os.path.join(ROOT, "quickjs-jit-ir.h")).read()
    out = []
    for m in re.finditer(r"\bJF_(\w+)\s*=\s*(0x[0-9a-fA-F]+|\d+)", text):
        out.append((int(m.group(2), 0), m.group(1).lower()))
    return [x for x in out if x[0] and x[0] & (x[0] - 1) == 0] or FB


def cmd_show(o):
    d = log(o, o.file[0])
    codes, exits = read_log(d)
    want, _, at = o.name.partition("@")
    hits = [c for c in codes.values() if c["name"] == want or str(c["no"]) == want]
    if at:
        hits = [c for c in hits if str(c["pc"]) == at]
    if not hits:
        sys.exit("no function %s; compiled: %s" % (o.name, ", ".join(sorted({c["name"] for c in codes.values()}))[:400]))
    c = hits[-1]            # the last one: earlier code was thrown away or is for another entry
    code = read_code(d, c["no"])
    parts = ["bytecode", "graph", "asm"] if o.part == "all" else [o.part]
    print("%s, entry %d%s, %s%s" % (c["name"], c["pc"], " on the interpreter's frame" if c["framed"] else "", c["at"],
                                    ", no code: " + c["why"] if c["why"] else ", %d bytes, %.2f ms" % (c["len"], c["ms"])))
    if len(hits) > 1:
        print("(%d compiles of it: numbers %s; a number may be given in place of the name)" % (len(hits), ", ".join(str(h["no"]) for h in hits)))
    if "bytecode" in parts:
        fb = feedback_names()
        for k, f in enumerate(code["fns"]):
            print("\n-- fn%d %s  %s  %s" % (k, f["name"], f["at"], f["info"]))
            for pc, op, line, seen, args in f["ins"]:
                s = "" if seen < 0 else ",".join(n for b, n in fb if seen & b)
                print("  %5d  line %-5d %-22s %-30s %s" % (pc, line, op, args, s))
            for ic in f.get("ics", []):
                print("     ic %s" % ic)
    if "graph" in parts:
        print()
        # the graph as built is of interest only when no code came of it
        cut = [i for i, l in enumerate(code["graph"]) if l.startswith("== jit graph, cleaned")]
        print("\n".join(code["graph"][cut[-1]:] if cut else code["graph"]))
    if "asm" in parts and c["why"] is None:
        show_asm(o, d, c, code, exits)
    return 0


def show_asm(o, d, c, code, exits):
    helper = names("quickjs-jit-ir.h", "JH_", "JH_COUNT")
    reason = names("quickjs-jit-ir.h", "JX_", "JX_NREASONS")
    node = {}
    for l in code["graph"]:
        m = re.match(r"\s+(\d+) (\S+)\s+(.*)$", l)
        if m:
            node[int(m.group(1))] = re.sub(r"\s*\{.*", "", m.group(3)) + ("  " + re.search(r"\{(fn\d+@\d+)", l).group(1) if "{fn" in l else "")
    arm = os.uname().machine in ("aarch64", "arm64")
    arch = ["-m", "aarch64"] if arm else ["-m", "i386:x86-64", "-M", "suffix"]
    dis = subprocess.run(["objdump", "-D", "-b", "binary", "--no-show-raw-insn", "--adjust-vma=0x%x" % code["base"]] + arch +
                         [os.path.join(d, "%d.bin" % c["no"])], stdout=subprocess.PIPE).stdout.decode(errors="replace")
    taken = collections.Counter()
    for (no, ex, r, fn, pc), n in exits.items():
        if no == c["no"]:
            taken[ex] += n
    print()
    for l in dis.splitlines():
        m = re.match(r"\s*([0-9a-f]+):\s+(.*)$", l)
        if not m:
            continue
        at = int(m.group(1), 16) - code["base"]
        for n in code["marks"].get(at, []):
            if n in node:
                print("                              ; %d %s" % (n, node[n]))
        text = re.sub(r"0x([0-9a-f]+)\b", lambda q: "+%d" % (int(q.group(1), 16) - code["base"])
                      if code["base"] <= int(q.group(1), 16) < code["base"] + code["len"] else q.group(0), m.group(2)).rstrip()
        call = [code["calls"][k] for k in range(at, at + 5) if k in code["calls"] and re.match(r"(call|jmp|bl?)\b", text)]
        print("%6d   %-52s%s" % (at, text, "; " + helper.get(call[0], "?") if call else ""))
    if code["exits"]:
        print("\nexits:")
        for k, (r, fn, pc) in sorted(code["exits"].items()):
            print("  %4d %-9s %-60s%s" % (k, reason.get(r, r), place(code, fn, pc), "  taken %d times" % taken[k] if taken[k] else ""))


def cmd_record(o):
    if len(o.file) != 2:
        sys.exit("record: a program, and the file to write")
    out = os.path.abspath(o.file[1])
    rc, text, _ = run(o, o.file[0], {"QJS_JIT_RECORD": out})
    if rc != 0 or not os.path.exists(out):
        sys.stdout.write(text)
        print("no profile: the program ended with %s" % rc)
        return 1
    data = open(out, "rb").read()
    print("%s: %d functions, %d bytes" % (o.file[1], int.from_bytes(data[8:12], "little"), len(data)))
    return 0


def cmd_slow(o):
    """Where the interpreter spends its time: its polls, by function and what the compiler had done about it by then."""
    d = log(o, o.file[0])
    n = collections.Counter()
    state = {0: "not looked at", 1: "being profiled", 2: "waits for code", 3: "refused", 6: "has code for its frame", 5: "not translated yet"}
    for line in open(os.path.join(d, "log.txt"), errors="replace"):
        w = line.split()
        if w[:1] == ["slow"] and len(w) >= 6:
            what = state.get(int(w[1]), w[1])
            if int(w[3]):
                what = "given up" + (" on a loop" if int(w[3]) & 2 else "")
            n[(w[4], w[5], "loop" if w[2] == "1" else "call", what)] += 1
    total = sum(n.values())
    print("%d polls in the interpreter" % total)
    for (name, at, how, what), k in n.most_common(o.top):
        print("%5.1f%%  %-28s %-4s %-18s %s" % (100.0 * k / total, name[:28], how, what, at))
    return 0


def cmd_helpers(o):
    """Static calls of helpers, by place; behind a check that never fails or not, that the graph shows."""
    d = log(o, o.file[0])
    codes, _ = read_log(d)
    helper = names("quickjs-jit-ir.h", "JH_", "JH_COUNT")
    n = collections.Counter()
    for no, c in codes.items():
        if c["why"] is not None or "exits" in c.get("kill", "") or (o.name and c["name"] != o.name and str(no) != o.name):
            continue
        code = read_code(d, no)
        done = [i for i, l in enumerate(code["graph"]) if l.startswith("== jit graph, cleaned")]
        for ln in code["graph"][done[-1] if done else 0:]:
            m = re.match(r"\s+(\d+) \S+\s+(CALL_[HAPW]) .*\[(\d+)\]", ln)
            if m and int(m.group(1)) in code["from"]:
                fn, pc = code["from"][int(m.group(1))]
                n[(helper.get(int(m.group(3)), m.group(3)), place(code, fn, pc))] += 1
    for (h, p), k in sorted(n.items(), key=lambda x: (x[0][0], -x[1])):
        print("%-16s %3d x  %s" % (h, k, p))
    return 0


def cmd_perf(o):
    d = os.path.abspath(o.dir)
    data = os.path.join(d, "perf.data")
    # perf reads maps from /tmp alone, so the samples are matched here
    for x in os.listdir(d):
        if re.match(r"perf-\d+\.map$", x):
            os.unlink(os.path.join(d, x))
    subprocess.run(["perf", "record", "-q", "-e", "instructions:u" if o.insn else "cycles:u", "-F", "1999", "-o", data] + command(o, o.file[0]),
                   env=env_of({"QJS_JIT_PERFMAP": d}), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    maps = []
    for x in os.listdir(d):
        if re.match(r"perf-\d+\.map$", x):
            for l in open(os.path.join(d, x), errors="replace"):
                a, n, s = l.rstrip("\n").split(" ", 2)
                maps.append((int(a, 16), int(n, 16), s))
    out = subprocess.run(["perf", "script", "-i", data, "-F", "ip,sym"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL).stdout.decode(errors="replace")
    c = collections.Counter()
    for l in out.splitlines():
        w = l.split(None, 1)
        if not w:
            continue
        ip, s = int(w[0], 16), w[1] if len(w) > 1 else "?"
        if s.startswith("[unknown"):
            for a, n, m in reversed(maps):      # the last one: memory of code thrown away is used again
                if a <= ip < a + n:
                    s = m
                    break
        c[s] += 1
    total = sum(c.values()) or 1
    jit = sum(n for s, n in c.items() if re.match(r"(jit|jit-loop|base|regexp)\S*:", s))
    interp = sum(n for s, n in c.items() if s.startswith("regvm_t_"))
    print("compiled code %.1f%%, interpreter %.1f%%, the rest of the engine %.1f%%" % (100 * jit / total, 100 * interp / total, 100 * (total - jit - interp) / total))
    for s, n in c.most_common(o.top):
        print("%6.2f%%  %s" % (100 * n / total, s))
    return 0


def cmd_callers(o):
    """Which places in compiled code the time in the engine comes from: the processor's own record of calls is followed up to them."""
    d = os.path.abspath(o.dir)
    data = os.path.join(d, "perf.data")
    ld = os.path.join(d, "log")
    shutil.rmtree(ld, ignore_errors=True)
    os.makedirs(ld)
    subprocess.run(["perf", "record", "-q", "-e", "cycles:u", "--call-graph", "lbr", "-F", "1499", "-o", data] + command(o, o.file[0]),
                   env=env_of({"QJS_JIT_LOG": ld}), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    codes, _ = read_log(ld)
    helper = names("quickjs-jit-ir.h", "JH_", "JH_COUNT")
    known, spans = {}, []
    for no, c in codes.items():
        if c["why"] is None:
            for l in open(os.path.join(ld, "%d.txt" % no), errors="replace"):
                if l.startswith("base "):
                    w = l.split()
                    spans.append((int(w[1], 16), int(w[3]), no))
    spans.reverse()             # memory of code thrown away is used again: the last one is most likely

    def where(ip):
        for a, n, no in spans:
            if a <= ip < a + n:
                code = known.setdefault(no, None) or known.update({no: read_code(ld, no)}) or known[no]
                at = [q for q in code["marks"] if q <= ip - a]
                for q in sorted(at, reverse=True):
                    for x in reversed(code["marks"][q]):
                        if x in code["from"]:
                            return place(code, *code["from"][x])
                return codes[no]["name"]
        return None
    out = subprocess.run(["perf", "script", "-i", data, "-F", "ip,sym"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL).stdout.decode(errors="replace")
    c, inner, memo, total, lost = collections.Counter(), collections.defaultdict(collections.Counter), {}, 0, 0
    for sample in out.split("\n\n"):
        fr = [l.split(None, 1) for l in sample.splitlines() if l.strip()]
        if not fr:
            continue
        total += 1
        below = "(the code itself)"
        for w in fr:
            sym = w[1] if len(w) > 1 else "?"
            if sym.startswith("[unknown"):
                ip = int(w[0], 16)
                if ip not in memo:
                    memo[ip] = where(ip)
                if memo[ip]:
                    c[(memo[ip], below)] += 1
                    inner[(memo[ip], below)][fr[0][1] if len(fr[0]) > 1 else "?"] += 1
                    break
            else:
                below = sym.replace(" (inlined)", "")
        else:
            lost += 1
    print("%.1f%% of the time has no compiled code above it" % (100 * lost / max(total, 1)))
    for (at, h), n in c.most_common(o.top):
        top = ", ".join("%s %d%%" % (x.split(" (")[0], 100 * k / n) for x, k in inner[(at, h)].most_common(3)) if h != "(the code itself)" else ""
        print("%6.2f%%  %-52s %-22s %s" % (100 * n / max(total, 1), at, h, top))
    return 0


def cmd_cost(o):
    """Instructions by operation of the graph, its own and those of the engine functions it calls; and by function."""
    d = os.path.abspath(o.dir)
    data = os.path.join(d, "perf.cost")
    ld = os.path.join(d, "log")
    shutil.rmtree(ld, ignore_errors=True)
    os.makedirs(ld)
    # a fixed number of instructions between samples, not too few: the kernel drops samples that come too fast
    subprocess.run(["perf", "record", "-q", "-e", o.event, "--call-graph", "lbr", "-c", str(o.period), "-o", data] + command(o, o.file[0]),
                   env=env_of({"QJS_JIT_LOG": ld}), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    codes, _ = read_log(ld)
    helper = names("quickjs-jit-ir.h", "JH_", "JH_COUNT")
    known, spans, hits, nodeof = {}, [], {}, {}
    for no, c in codes.items():
        if c["why"] is None:
            for l in open(os.path.join(ld, "%d.txt" % no), errors="replace"):
                if l.startswith("base "):
                    w = l.split()
                    spans.append((int(w[1], 16), int(w[3]), no))
    spans.reverse()

    def load(no):
        if no not in known:
            code = read_code(ld, no)
            node, cut = {}, [i for i, l in enumerate(code["graph"]) if l.startswith("== jit graph, cleaned")]
            for l in code["graph"][cut[-1] if cut else 0:]:
                m = re.match(r"\s+(\d+) (\S+)\s+(\S+)(.*)$", l)
                if m:
                    k = re.search(r"\[(\d+)\]", m.group(4))
                    name = m.group(3)
                    if name.startswith("CALL_") and name != "CALL_JIT" and k:
                        name += " " + helper.get(int(k.group(1)), k.group(1))
                    node[int(m.group(1))] = name
            known[no] = (code, node, sorted(code["marks"]))
        return known[no]

    def where(ip):
        for a, n, no in spans:
            if a <= ip < a + n:
                code, node, at = load(no)
                k = bisect.bisect_right(at, ip - a) - 1
                name, at2 = "(entry and exits)", ""
                while k >= 0:
                    got = [x for x in code["marks"][at[k]] if x in node and not node[x].startswith(("CONST", "PHI"))]
                    if got:
                        name = node[got[-1]]
                        if o.nodes and re.search(o.nodes, name):
                            hits[(no, got[-1])] = hits.get((no, got[-1]), 0)
                            nodeof[ip] = (no, got[-1])
                        at2 = place(code, *code["from"][got[-1]]) if got[-1] in code["from"] else ""
                        break
                    k -= 1
                c = codes[no]
                return name, "%s %s%s" % (c["name"], c["at"].rsplit("/", 1)[-1], "@%d" % c["pc"] if c["pc"] else ""), at2
        return None
    out = subprocess.run(["perf", "script", "-i", data, "-F", "ip,sym"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL).stdout.decode(errors="replace")
    inner, leaf = collections.defaultdict(collections.Counter), collections.defaultdict(collections.Counter)
    places = collections.Counter()
    own, below, fown, fbelow, memo, total, lost = (collections.Counter(), collections.Counter(), collections.Counter(), collections.Counter(), {}, 0,
                                                    collections.Counter())
    for sample in out.split("\n\n"):
        fr = [l.split(None, 1) for l in sample.splitlines() if l.strip()]
        if not fr:
            continue
        total += 1
        for i, w in enumerate(fr):
            if len(w) < 2 or w[1].startswith("[unknown"):
                ip = int(w[0], 16)
                if ip not in memo:
                    memo[ip] = where(ip) or (where(ip - 1) if i else None)
                if memo[ip]:
                    op, fn, at2 = memo[ip]
                    places[(op, at2)] += 1
                    if i == 0 and ip in nodeof:
                        hits[nodeof[ip]] += 1
                    if i and len(fr[i - 1]) > 1 and fr[i - 1][1].startswith("js_jit_exit"):
                        op = "(left for the interpreter) " + fn
                    (below if i else own)[op] += 1
                    (fbelow if i else fown)[fn] += 1
                    if i:
                        # the engine functions from the call down, without those that only pass it on
                        way = [x[1].split(" (")[0] for x in reversed(fr[:i]) if not re.match(r"(jh_call|jit_call|js_jit_call|regvm_call_native|JS_Call|jh_poll|js_call_c_function)", x[1])]
                        inner[op][way[0] if way else fr[0][1]] += 1
                        leaf[op][fr[0][1].split(" (")[0]] += 1
                    break
        else:
            lost[fr[0][1].split(" (")[0] if len(fr[0]) > 1 else "?"] += 1
    g = o.period / 1e9
    print("%.2f G instructions: %.2f in compiled code, %.2f in what it calls, %.2f elsewhere" % (total * g, sum(own.values()) * g, sum(below.values()) * g,
                                                                                               sum(lost.values()) * g))
    print("\n   own  engine  operation")
    for op, n in (own + below).most_common(o.top):
        print("%6.3f %6.3f  %s" % (own[op] * g, below[op] * g, op))
    print("\n   own  engine  function")
    for fn, n in (fown + fbelow).most_common(o.top):
        print("%6.3f %6.3f  %s" % (fown[fn] * g, fbelow[fn] * g, fn))
    print("\nplaces")
    for (op, at2), n in places.most_common(o.top * 2):
        print("%6.3f  %-26s %s" % (n * g, op, at2))
    if hits:
        print("\nnodes")
        for (no, k), n in sorted(hits.items(), key=lambda x: -x[1])[:o.top]:
            text = [l for l in known[no][0]["graph"] if re.match(r"\s+%d \S" % k, l)]
            print("%6.3f  %s, code %d: %s" % (n * g, codes[no]["name"], no, text[-1].strip() if text else k))
    print("\nwhat the engine does for them:")
    for op, n in below.most_common(12):
        print("%6.3f  %s: %s | %s" % (n * g, op, ", ".join("%s %.3f" % (x, k * g) for x, k in inner[op].most_common(14)),
                                      ", ".join("%s %.3f" % (x, k * g) for x, k in leaf[op].most_common(10))))
    print("\nelsewhere: " + ", ".join("%s %.3f" % (x, n * g) for x, n in lost.most_common(12)))
    return 0


def cmd_bisect(o):
    f = o.file[0]
    rc0, want, _ = run(o, f, MODES["off"])

    def good(n):
        rc, got, _ = run(o, f, dict(MODES["jit"], QJS_JIT_MAX=str(n)))
        if o.bad:                           # the output has times in it: only what it must not say counts
            return rc == rc0 and not re.search(o.bad, got)
        return rc == rc0 and got == want
    lo, hi = 0, 1
    if not good(0):
        print("wrong without optimized code: look at --mode base")
        return 1
    while good(hi):
        lo = hi
        hi *= 2
        if hi > 1 << 16:
            print("no difference")
            return 0
    while hi - lo > 1:
        mid = (lo + hi) // 2
        if good(mid):
            lo = mid
        else:
            hi = mid
    d = os.path.join(o.dir, "log")
    os.makedirs(d, exist_ok=True)
    run(o, f, {"QJS_JIT_LOG": d, "QJS_JIT_MAX": str(hi)})
    codes = [c for c in read_log(d)[0].values() if c["why"] is None]
    print("wrong from compiled function %d on: %s" % (hi, "%s@%d%s %s (show FILE %d)" % (
        codes[-1]["name"], codes[-1]["pc"], " framed" if codes[-1]["framed"] else "", codes[-1]["at"], codes[-1]["no"]) if codes else "?"))
    return 1


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("what", choices=["run", "list", "show", "helpers", "perf", "callers", "slow", "record", "bisect", "cost"])
    p.add_argument("file", nargs="+")
    p.add_argument("--qjs", default=os.environ.get("QJS"))
    p.add_argument("--dir")
    p.add_argument("--args")
    p.add_argument("--event", default="instructions:u")
    p.add_argument("--part", default="all", choices=["bytecode", "graph", "asm", "all"])
    p.add_argument("--mode")
    p.add_argument("--profile")
    p.add_argument("--no-perf", action="store_true")
    p.add_argument("--bad")
    p.add_argument("--nodes", metavar="REGEX", help="cost: the single nodes of these operations, too")
    p.add_argument("--insn", action="store_true", help="perf: sample instructions in place of cycles")
    p.add_argument("--top", type=int, default=30)
    p.add_argument("--period", type=int, default=5000011, help="cost: instructions between two samples; fewer and the kernel drops samples, first of all in fast code")
    p.add_argument("--timeout", type=int, default=120)
    o = p.parse_args()
    if not o.qjs:
        p.error("no engine: --qjs PATH or $QJS")
    o.qjs = os.path.abspath(o.qjs)
    o.dir = os.path.abspath(o.dir or os.path.join(os.path.dirname(o.qjs), "jit-log"))
    os.makedirs(o.dir, exist_ok=True)
    o.name = None
    if o.what == "show" and len(o.file) != 2:
        p.error("show FILE NAME")
    if o.what in ("show", "helpers") and len(o.file) == 2:
        o.name = o.file.pop()
    return {"run": cmd_run, "list": cmd_list, "show": cmd_show, "helpers": cmd_helpers, "perf": cmd_perf, "callers": cmd_callers, "slow": cmd_slow, "record": cmd_record, "bisect": cmd_bisect, "cost": cmd_cost}[o.what](o)


if __name__ == "__main__":
    sys.exit(main())
