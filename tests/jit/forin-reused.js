// for-in loops one after the other, nested, left early, over objects that change while they are walked; short arrays made by engine functions; objects that outgrow their room.
const out = typeof print === "function" ? print : console.log;
function check(a, b, w) { if (a !== b) throw Error(w + ": " + a + " instead of " + b); }
function names(o) { let s = ""; for (const k in o) s += k + ","; return s; }
function sum(o) { let s = 0; for (const k in o) s += o[k]; return s; }
function nested(a, b) { let n = 0; for (const x in a) for (const y in b) n += a[x] * b[y]; return n; }
function early(o, stop) { let n = 0; for (const k in o) { if (k === stop) break; n++; } return n; }
function grow(o) { let s = ""; for (const k in o) { s += k; o["z" + s.length] = 1; } return s; }
function drop(o) { let s = ""; for (const k in o) { s += k; delete o.c; } return s; }
function rec(o, d) { let n = 0; for (const k in o) { n += o[k]; if (d > 0) n += rec(o, d - 1); } return n; }
function* walk(o) { for (const k in o) yield k; }
function thrower(o) { try { for (const k in o) { if (k === "b") throw k; } } catch (e) { return e; } }
function copy(src, skip) { const r = {}; for (const k in src) if (k !== skip) r[k] = src[k]; return r; }
function keys(o) { const k = Object.keys(o); return k.length + k[0] + k[k.length - 1]; }
class P { constructor(n) { this.a = n; this.b = 1; } } P.prototype.inherited = 5;
const A = { a: 1, b: 2, c: 3 }, B = { x: 1, y: 2 }, proto = { p: 1 }, C = Object.create(proto); C.own = 2;
const big = { a: 1, b: 2, c: 3, d: 4, e: 5, f: 6, g: 7, h: 8, i: 9, j: 10 };
const kept = [];
for (let r = 0; r < 20000; r++) {
    check(names(A), "a,b,c,", "names"); check(names(B), "x,y,", "names2"); check(names(C), "own,p,", "prototype"); check(names(null), "", "null"); check(names([7, 8]), "0,1,", "array");
    check(names("ab"), "0,1,", "string"); check(sum({ a: r, b: 1 }), r + 1, "fresh"); check(nested(A, B), 18, "nested"); check(early(A, "b"), 1, "early"); check(names(A), "a,b,c,", "after early");
    check(rec(B, 2), 3 + 2 * (3 + 2 * 3), "recursive"); check(thrower(A), "b", "thrown"); check(names(new P(1)), "a,b,inherited,", "class");
    if (r % 10 === 0) { check(grow({ a: 1, b: 2 }), "ab", "grow"); check(drop({ a: 1, b: 2, c: 3 }), "ab", "drop"); const w = walk(A); w.next(); check(names(B), "x,y,", "beside a generator"); check([...w].join(), "b,c", "generator"); }
    const c = copy(big, "d"); check(sum(c), 51, "copy"); check(Object.keys(c).length, 9, "copy keys"); if (r % 200 === 0) kept.push(c, Object.keys(A), Object.entries(B));
    check(keys(A), "3ac", "keys"); const k = Object.keys(A); k.push("d"); k[0] = "z"; check(k.join(""), "zbcd", "keys changed"); check(Object.keys(A).join(""), "abc", "keys again");
    const e = Object.entries(B); check(e[1][0] + e[1][1], "y2", "entries"); check(Array.from([1, 2, 3]).length, 3, "from"); check([...new Map([[r, 1]])][0][0], r, "map pairs");
}
Object.defineProperty(P.prototype, "inherited", { enumerable: false }); check(names(new P(1)), "a,b,", "prototype changed");
Object.prototype.extra = 1; check(names(A), "a,b,c,extra,", "Object.prototype"); delete Object.prototype.extra; check(names(A), "a,b,c,", "and back");
for (let i = 0; i < kept.length; i += 3) { check(sum(kept[i]), 51, "kept copy"); check(kept[i + 1].join(), "a,b,c", "kept keys"); check(kept[i + 2].join(), "x,1,y,2", "kept entries"); }
out("ok");
