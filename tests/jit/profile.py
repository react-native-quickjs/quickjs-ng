#!/usr/bin/env python3
"""Record a profile of every test program and run the program with it.

    tests/jit/profile.py <qjs of a build with QJS_JIT_DEBUG> [scratch directory] [seed]

What a program prints must not depend on the profile: not on a good one, not on one whose feedback is wrong, and a damaged file is refused.
"""
import os, random, re, struct, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

HEAD, FN = 12, 24
WRONG = 6                                               # profiles with wrong feedback, per program


def run(qjs, js, **env):
    e = {k: v for k, v in os.environ.items() if not k.startswith("QJS_JIT")}
    e.update({"QJS_JIT_" + k: v for k, v in env.items()})
    try:
        r = subprocess.run([qjs, js], env=e, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=60)
    except subprocess.TimeoutExpired:
        return "too slow", b"", ""
    return r.returncode, r.stdout, r.stderr.decode("latin1")


def feedback_bytes(data):
    """Where the file holds feedback values, not lengths: they may be anything."""
    at, n, out = HEAD, struct.unpack_from("<I", data, 8)[0], []
    for _ in range(n):
        size = struct.unpack_from("<I", data, at + 16)[0]
        q, end = at + FN, at + FN + size
        while q < end:
            while data[q] == 0xFF:
                q += 1
            out.append(q + 1)
            q += 2
        at = end
    return out


def check(qjs, js, folder, seed):
    name = os.path.basename(js)[:-3]
    rnd = random.Random("%s %s" % (name, seed))
    file = os.path.join(folder, name + ".prof")
    bad, used = [], 0
    _, want, _ = run(qjs, js, MODE="off")

    def same(what, path, refused=False, **env):
        nonlocal used
        rc, out, err = run(qjs, js, PROFILE=path, STATS="1", **env)
        if rc != 0 or out != want:
            bad.append("%s: %s, exit code %s" % (name, what, rc))
        if ("is no profile" in err) != refused:
            bad.append("%s: %s was %s" % (name, what, "refused" if not refused else "not refused"))
        return sum(int(n) for n in re.findall(r"(\d+) from a profile", err))     # a line per runtime

    rc, out, _ = run(qjs, js, RECORD=file, SYNC="1")
    if rc != 0 or out != want:
        return ["%s: recording, exit code %s" % (name, rc)], 0
    data = open(file, "rb").read()
    used += same("its own profile", file, SYNC="1", VERIFY="1")
    used += same("its own profile, compiled in the background", file, SYNC="0")
    places = feedback_bytes(data)
    for i in range(WRONG if places else 0):
        d = bytearray(data)
        for p in rnd.sample(places, max(1, len(places) * (i + 1) // (2 * WRONG))):
            d[p] = rnd.randrange(1, 256)
        path = os.path.join(folder, "%s.wrong%d" % (name, i))
        open(path, "wb").write(d)
        same("wrong feedback %d" % i, path, SYNC="1", VERIFY="1")
    for what, d in (("cut", data[:-1]), ("longer", data + b"\0"), ("other", b"X" + data[1:]), ("count", data[:8] + b"\xff\xff\xff\xff" + data[12:]),
                    ("header", data[:7])):
        path = os.path.join(folder, "%s.%s" % (name, what))
        open(path, "wb").write(d)
        same("a damaged file (%s)" % what, path, refused=True, SYNC="1")
    return bad, used


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    qjs = os.path.abspath(sys.argv[1])
    folder = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(qjs), "jit-profile-test")
    seed = sys.argv[3] if len(sys.argv) > 3 else "1"
    os.makedirs(folder, exist_ok=True)
    here = os.path.dirname(os.path.abspath(__file__))
    tests = sorted(os.path.join(here, f) for f in os.listdir(here) if f.endswith(".js"))
    with ThreadPoolExecutor(3) as pool:
        results = list(pool.map(lambda js: check(qjs, js, folder, seed), tests))
    bad = [b for r in results for b in r[0]]
    if not sum(r[1] for r in results):
        bad.append("no function was compiled from a profile")
    print("\n".join("FAIL " + b for b in bad) or "jit profile tests: ok, %d functions compiled from profiles" % sum(r[1] for r in results))
    sys.exit(1 if bad else 0)


main()
