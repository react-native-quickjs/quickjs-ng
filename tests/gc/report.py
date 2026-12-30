#!/usr/bin/env python3
"""Reads a record of stops (quickjs-gctrace.inc). usage: report.py FILE [-v]
Prints for the frames, without the time the heap was built: the longest stops, how many are over 1, 2, 4, 8 and 16 ms, the least share of time that the
program had in any 10 and 50 ms of its work, and which part of memory work the time went to. -v: the ten longest stops with their parts."""
import sys

def read(path):
    names, marks, stops, small = [], [], [], (0, 0)
    for line in open(path):
        w = line.split()
        if w[0] == "#":
            if w[1] == "small":
                small = (int(w[2]), int(w[3]) / 1e6)
            else:
                names = w[8:]
            continue
        v = list(map(int, w))
        if v[1] == 0:
            marks.append((v[0], v[6]))
        else:
            stops.append(v)
    return names, marks, stops, small

def least_share(stops, begin, end, width):
    """The least share of any window of `width` ns that is not stops. The worst window begins with a stop or ends with one."""
    s = [(a, a + n) for a, n in stops if begin <= a < end]
    worst = 0
    for at in [a for a, _ in s] + [e - width for _, e in s]:
        lo, hi = at, at + width
        t = 0
        import bisect
        i = bisect.bisect_left(s, (lo, 0))
        if i:
            t += max(0, min(hi, s[i - 1][1]) - lo)
        while i < len(s) and s[i][0] < hi:
            t += min(hi, s[i][1]) - s[i][0]
            i += 1
        worst = max(worst, t)
    return 100 * (1 - worst / width)

def main():
    names, marks, stops, small = read(sys.argv[1])
    begin = next((t for t, m in marks if m == 2), 0)
    end = next((t for t, m in marks if m == 4), 1 << 62)
    run = [s for s in stops if begin <= s[0] < end]
    built = [s for s in stops if s[0] < begin]
    ms = lambda ns: ns / 1e6
    lens = sorted((s[1] for s in run), reverse=True)
    q = lambda p: ms(lens[int(len(lens) * (1 - p))]) if lens else 0
    top = lens[0] if lens else 0
    over = " ".join(str(sum(1 for n in lens if n > k * 1e6)) for k in (1, 2, 4, 8, 16))
    pairs = [(s[0], s[1]) for s in run]
    print(f"max {ms(top):8.2f} ms  99.9% {q(.999):7.2f}  99% {q(.99):7.2f}  over 1/2/4/8/16: {over:18s} share10 {least_share(pairs, begin, end, 10**7):3.0f}%"
          f" share50 {least_share(pairs, begin, end, 5 * 10**7):3.0f}%  stops {len(run)} total {ms(sum(lens)):.0f} ms  building: max {ms(max((s[1] for s in built), default=0)):.1f}")
    part = lambda ss: sorted(((sum(s[7 + i] for s in ss), n) for i, n in enumerate(names)), reverse=True)
    show = lambda ss: " ".join(f"{n} {ms(t):.1f}" for t, n in part(ss) if t > 5e4)
    print("  time by part:       ", show(run))
    print("  in stops over 2 ms: ", show([s for s in run if s[1] > 2e6]) or "none")
    if "-v" in sys.argv:
        for s in sorted(run, key=lambda s: -s[1])[:10]:
            print(f"  at {ms(s[0] - begin):8.1f} {ms(s[1]):7.2f} ms looked {s[2]} freed {s[3]} heap {s[4] >> 20} -> {s[5] >> 20} MB: {show([s])}")

main()
