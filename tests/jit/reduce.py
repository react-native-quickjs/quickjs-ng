#!/usr/bin/env python3
"""Make a program on which the JIT and the interpreter differ as small as possible.

    reduce.py QJS FILE.js OUT.js [NAME=VALUE...]     the settings under which they differ (fuzz.py prints them)

Takes away lines, bracketed parts and operands for as long as the two still differ in the same way: another output, another exit code,
or a message that starts like the first one."""
import os, re, subprocess, sys

qjs, src, out = sys.argv[1:4]
env = {**os.environ, **dict(a.split("=", 1) for a in sys.argv[4:])}
tmp = out + ".try.js"

def run(e, limit):
    try:
        r = subprocess.run([qjs, tmp], env=e, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=limit)
        return r.returncode, r.stdout
    except subprocess.TimeoutExpired:
        return "time", b""

def kind(text):
    with open(tmp, "w") as f:
        f.write(text)
    a = run({**env, "QJS_JIT_MODE": "off"}, 3)
    if a[0] == "time" or b"SyntaxError" in a[1]:
        return None
    b = run(env, 10)
    if a == b:
        return None
    if b[0] != a[0]:
        return f"exit {b[0]}"
    m = re.search(rb"^(jit \w+[^:]*):.*?(\w+ \w+ \w+)$", b[1], re.M)
    return (m.group(1) + b" " + m.group(2)).decode() if m else "output"

text = open(src).read()
want = kind(text)
if want is None:
    sys.exit("they do not differ")
print("difference:", want)
tries = 0

def ok(t):
    global tries
    tries += 1
    return t != text and kind(t) == want

def lines():
    global text
    n = max(1, len(text.split("\n")) // 2)
    while n >= 1:
        i = 0
        while True:
            ls = text.split("\n")
            if i >= len(ls):
                break
            t = "\n".join(ls[:i] + ls[i + n:])
            if ok(t):
                text = t
            else:
                i += n
        n //= 2

def close(t, i):
    """The end of the bracket that opens at i."""
    d = 0
    for j in range(i, len(t)):
        d += t[j] in "([{"
        d -= t[j] in ")]}"
        if d == 0:
            return j + 1
    return -1

def brackets():
    global text
    i = 0
    while i < len(text):
        if text[i] in "([{":
            j = close(text, i)
            if j > 0:
                inner = text[i + 1:j - 1]
                for new in ("0", "1", "", inner, text[i] + text[j - 1]) if text[i] == "(" else ("", inner, text[i] + text[j - 1]):
                    t = text[:i] + new + text[j:]
                    if len(t) < len(text) and ok(t):
                        text = t
                        break
        i += 1

def tokens():
    global text
    pats = [r"else ", r"[\w.\]\[]+ (?:[-+*/%|&^<>=!]+|instanceof) ", r" (?:[-+*/%|&^<>=!]+|instanceof) [\w.]+", r"[^\n;{}]+;", r"[-+~!]", r", [^,()\n]+", r"\bif \([^\n]*?\) ", r"\w+: [^,}\n]+, ", r"Math\.\w+"]
    for p in pats:
        i = 0
        while True:
            m = re.compile(p).search(text, i)
            if not m:
                break
            t = text[:m.start()] + text[m.end():]
            if ok(t):
                text = t
                i = m.start()
            else:
                i = m.start() + 1

while True:
    n = len(text)
    lines(); brackets(); tokens()
    with open(out, "w") as f:
        f.write(text)
    if len(text) >= n * .98:
        break
os.unlink(tmp)
print(f"{len(open(src).read())} -> {len(text)} characters, {tries} tries")
