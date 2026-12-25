// The default order of strings: all lengths of arrays, common beginnings, zeros, repeated ones, arrays of all kinds.
const out = typeof print === "function" ? print : console.log;
let seed = 7; function rnd(n) { seed = (seed * 1103515245 + 12345) & 0x7fffffff; return seed % n; }
function slow(a) { const b = a.slice(); for (let i = 1; i < b.length; i++) { const x = b[i]; let j = i; for (; j > 0 && b[j - 1] > x; j--) b[j] = b[j - 1]; b[j] = x; } return b; }
function word() { const n = rnd(14); let s = rnd(3) ? "" : "common/prefix/"; for (let i = 0; i < n; i++) s += String.fromCharCode(rnd(4) ? 97 + rnd(3) : rnd(256)); return s; }
function check(a, b, w) { if (a !== b) throw Error(w + ": " + JSON.stringify(a) + " instead of " + JSON.stringify(b)); }
const kept = [];
for (let r = 0; r < 3000; r++) {
    const n = r % 40 === 0 ? 65 + rnd(300) : rnd(30), a = Array.from({ length: n }, word); if (r % 7 === 0) a.sort(); if (r % 7 === 1) a.sort().reverse();
    const want = slow(a), copy = [...a]; check(copy.sort(), copy, "itself"); check(copy.join("|"), want.join("|"), "order " + n); copy.push("last"); check(copy.length, n + 1, "length"); if (r % 100 === 0) kept.push([copy, want]);
    const o = {}; for (const w of a) o["k" + w] = 1; check(Object.keys(o).sort().join("|"), slow(Object.keys(o)).join("|"), "keys");
}
for (const [a, b] of kept) check(a.slice(0, -1).join("|"), b.join("|"), "kept");
check(["b", undefined, "a"].sort().join(), "a,b,", "undefined"); check([3, "20", 1].sort().join(), "1,20,3", "mixed"); check(["日", "a", "é"].sort().join(), "a,é,日", "wide"); check(["b", , "a"].sort().join(), "a,b,", "hole");
let e = ""; try { Object.freeze(["b", "a"]).sort(); } catch (x) { e = x.name; } check(e, "TypeError", "frozen");
const c = ["b", "a"]; c.toString = () => "x"; check(c.sort()[0], "a", "own property"); class A extends Array {} const d = A.of("b", "a"); check(d.sort()[0], "a", "derived"); check(["b", "a"].toSorted()[0], "a", "toSorted");
const many = JSON.parse("{" + Array.from({ length: 300 }, (_, i) => '"key' + (i * 7919 % 300) + '":' + i).join() + "}"); check(Object.keys(many).length, 300, "parsed"); check(many.key0, 0, "first"); check(many["key" + (299 * 7919 % 300)], 299, "last"); delete many.key0; check("key0" in many, false, "deleted"); many.key0 = 5; check(Object.keys(many).pop(), "key0", "added");
const list = JSON.parse("[" + Array.from({ length: 50 }, (_, i) => "{" + Array.from({ length: 40 }, (_, k) => '"f' + k + '":' + (i + k)).join() + "}").join() + "]"); for (let i = 0; i < 50; i++) { check(list[i].f39, i + 39, "row"); check(Object.keys(list[i]).length, 40, "fields"); }
out("ok");
