// Short loops over a Map or a Set: nested over the same one, left early, over an iterator the program holds, changed while they run, and with functions
// of the program in place of the engine's.
function eq(a, b, m) { if (a !== b) throw new Error((m || "") + ": got " + String(a) + ", expected " + String(b)); }
var st = new Set([1, 2, 3]), mp = new Map([[1, 10], [2, 20], [3, 30]]), k;
function sum(s) { var n = 0; for (var v of s) n += v; return n; }
function pairs(m) { var n = 0; for (var [a, b] of m) n += a * b; return n; }
function nested(s) { var n = 0; for (var a of s) for (var b of s) n += a * b; return n; }
function early(s) { for (var v of s) if (v === 2) return v; return 0; }
function held(s) { var it = s[Symbol.iterator](), n = 0; for (var v of it) { n += v; if (v === 2) break; } for (v of it) n += 100 * v; return n + (it.next().done ? 1000 : 0); }
function grow() { var s = new Set([1]), n = 0; for (var v of s) { n += v; if (v < 5) s.add(v + 1); if (v === 3) s.delete(1); } return n; }
function inside(s, d) { var n = 0; for (var v of s) n += d > 0 ? inside(s, d - 1) : v; return n; }
function* step(s) { for (var v of s) yield v; }
function twoAtOnce() { var a = step(st), b = step(st), r = ""; for (;;) { var x = a.next(), y = b.next(); if (x.done) return r + y.done; r += x.value + "" + y.value; } }
for (k = 0; k < 2000; k++) {
    eq(sum(st), 6, "set"); eq(sum(mp.values()), 60, "values"); eq(sum(mp.keys()), 6, "keys"); eq(pairs(mp), 140, "pairs"); eq(pairs(st.entries()), 14, "entries");
    eq(nested(st), 36, "nested"); eq(early(st), 2, "early"); eq(held(st), 1303, "held"); eq(grow(), 15, "grows"); eq(sum(new Set), 0, "empty");
}
for (k = 0; k < 50; k++) { eq(inside(st, 3), 162, "deep"); eq(twoAtOnce(), "112233true", "generators"); }
// entries go and come while a long loop is at them
function fill(n) { var m = new Map; for (var i = 0; i < n; i++) m.set("k" + i, { v: i }); return m; }
function changing(n, what) {
    var m = fill(n), r = "", i = 0;
    for (var v of m.values()) {
        r += v.v + ",";
        if (what === 0 && v.v % 3 === 0) m.delete("k" + v.v);
        if (what === 1 && v.v % 3 === 0) m.delete("k" + (v.v + 1));
        if (what === 2 && v.v === 10) m.clear();
        if (what === 3 && v.v === 10) { m.clear(); m.set("new", { v: 99 }); }
        if (what === 4 && v.v < 50) { m.delete("k" + v.v); m.set("k" + v.v, { v: v.v + 50 }); }
        if (++i > 200) break;
    }
    return r + m.size;
}
function changingPairs(n) { var m = fill(n), r = 0; for (var [k, v] of m) { r += v.v; if (v.v & 1) { m.delete(k); m.delete("k" + (v.v + 2)); } } return r * 1000 + m.size; }
var expected = [[], [], [], [], []].map(function (x, what) {
    var out = "", i, gone = {};
    if (what === 0) { for (i = 0; i < 40; i++) out += i + ","; return out + 26; }
    if (what === 1) { for (i = 0; i < 40; i++) if (!gone[i]) { out += i + ","; if (i % 3 === 0) gone[i + 1] = 1; } return out + (40 - 13); }
    for (i = 0; i <= 10; i++) out += i + ",";
    if (what === 2) return out + 0;
    if (what === 3) return out + "99,1";
    for (; i < 40; i++) out += i + ","; for (i = 50; i < 90; i++) out += i + ","; return out + 40;
});
for (k = 0; k < 300; k++) { for (var w = 0; w < 5; w++) eq(changing(40, w), expected[w], "changing " + w); eq(changingPairs(40), 570020, "pairs changing"); }
// the program gets hold of the loop's iterator through `return`
var proto = Object.getPrototypeOf(new Set()[Symbol.iterator]()), seen = [];
proto.return = function () { seen.push(this); return {}; };
for (k = 0; k < 200; k++) eq(early(st), 2, "early with return");
delete proto.return;
eq(seen.length, 200, "seen"); eq(new Set(seen).size, 200, "each its own");
for (k = 0; k < 200; k++) { eq(sum(seen[k]), 3, "the rest"); eq(sum(st), 6, "beside it"); eq(sum(seen[k]), 0, "ended"); }
// `next` and the iterator's maker replaced
var next = proto.next, got = [];
proto.next = function () { got.push(this); return next.call(this); };
for (k = 0; k < 200; k++) eq(sum(st), 6, "next of the program");
eq(new Set(got).size, 200, "each loop its own");
proto.next = next;
for (k = 0; k < 200; k++) { eq(sum(st), 6, "next put back"); eq(sum(got[0]), 0, "still at its end"); }
var maker = Set.prototype[Symbol.iterator];
Set.prototype[Symbol.iterator] = function () { return [7, 8][Symbol.iterator](); };
for (k = 0; k < 200; k++) eq(sum(st), 15, "maker of the program");
Set.prototype[Symbol.iterator] = maker;
st[Symbol.iterator] = function () { return mp.keys(); };
for (k = 0; k < 200; k++) eq(sum(st), 6, "its own maker");
delete st[Symbol.iterator];
class Mine extends Set { *[Symbol.iterator]() { yield 5; yield* super[Symbol.iterator](); } }
var mine = new Mine([1, 2]);
for (k = 0; k < 200; k++) eq(sum(mine), 8, "class");
Set.prototype[Symbol.iterator] = Map.prototype[Symbol.iterator];
for (k = 0; k < 20; k++) { var ok = false; try { sum(st); } catch (e) { ok = e instanceof TypeError; } eq(ok, true, "maker of the other kind"); }
Set.prototype[Symbol.iterator] = maker;
