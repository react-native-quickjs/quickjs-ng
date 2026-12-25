// Arrays of 9 to 300 elements made by copying: read, changed, grown, cut, kept, in cycles, from every maker.
const out = typeof print === "function" ? print : console.log;
function check(a, b, w) { if (a !== b) throw Error(w + ": " + String(a) + " instead of " + String(b)); }
const src = {}; for (const n of [9, 12, 13, 16, 17, 40, 64, 65, 100, 129, 200, 256, 257, 300]) src[n] = Array.from({ length: n }, (_, i) => i % 3 ? { v: i } : i % 2 ? "s" + i : i);
const kept = []; let turn = 0;
function same(a, b, w) { check(a.length, b.length, w + " length"); for (let i = 0; i < a.length; i += 7) check(a[i], b[i], w + " at " + i); check(a[a.length - 1], b[b.length - 1], w + " last"); }
function round(s) {
    const n = s.length, a = [...s]; same(a, s, "spread");
    const b = s.slice(1); check(b.length, n - 1, "slice"); check(b[n - 2], s[n - 1], "slice last");
    const c = s.map(x => ({ x })); check(c[n - 1].x, s[n - 1], "map"); check(c.length, n, "map length");
    const d = s.filter((x, i) => i % 2 === 0); check(d.length, (n + 1) >> 1, "filter"); check(d[1], s[2], "filter 1");
    const e = [...s, a, 5]; check(e.length, n + 2, "spread+2"); check(e[n], a, "spread item");
    const f = s.concat([1, a]); check(f[n + 1], a, "concat"); check(f.length, n + 2, "concat length");
    a[2] = { fresh: turn }; a[0] = a; check(a[2].fresh, turn, "store"); a.push({ pushed: n }); check(a[n].pushed, n, "push"); check(a.length, n + 1, "push length");
    b.length = 5; check(b.length, 5, "cut"); b[5] = "x"; check(b.join().split(",").length, 6, "grown");
    c.reverse(); check(c[0].x, s[n - 1], "reverse"); c.pop(); c.shift(); check(c.length, n - 2, "pop and shift");
    d[d.length + 3] = 1; check(d[d.length - 2], undefined, "hole"); d.name = "d"; check(d.name, "d", "property");
    const [p, , q, ...rest] = [...s]; check(p, s[0], "pattern"); check(q, s[2], "pattern 2"); check(rest.length, n - 3, "rest");
    const g = Object.freeze([...s]); check(Object.isFrozen(g), true, "frozen"); let t = 0; for (const x of g) if (x === s[n - 1]) t++; check(t >= 1, true, "for of");
    if (turn++ % 50 === 0) kept.push([s, a, c, e, g, [...s].map((x, i) => [i, x])]);
    return e;
}
for (let r = 0; r < 500; r++) for (const n in src) round(src[n]);
for (const [s, a, c, e, g, m] of kept) { const n = s.length; check(a[0], a, "cycle"); check(a[n].pushed, n, "kept push"); check(c[0].x, s[n - 2], "kept map"); same(g, s, "kept"); check(e[n], a, "kept item"); check(m[n - 1][1], s[n - 1], "kept pair"); }
const own = { [Symbol.iterator]: function* () { yield 1; yield 2; } }; check([...own].length, 2, "own iterator"); check([..."a😀b"].length, 3, "string");
let threw = 0; for (let i = 0; i < 3000; i++) { try { [...(i % 2 ? [i] : i)]; } catch (e) { threw++; } } check(threw, 1500, "not iterable");
Array.prototype[Symbol.iterator] = function* () { yield "mine"; }; check([...src[9]][0], "mine", "changed iterator");
out("ok");
