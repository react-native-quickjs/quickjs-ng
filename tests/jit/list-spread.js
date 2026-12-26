// Lists that begin with a spread and go on: with single elements, holes, more spreads, and calls that look at what is there.
const log = typeof print === "function" ? print : console.log;
const make = n => Array.from({ length: n }, (_, i) => (i % 3 ? i : { i }));
const one = (a, x) => [...a, x], three = (a, x) => [...a, x, x + 1, "z"], holes = (a, x) => [...a, , x, ,], two = (a, b, x) => [...a, x, ...b, x];
const obj = (a, o) => [...a, { o }], branch = (a, x) => [...a, x > 5 ? x : [x], x && 1], nested = (a, x) => [...a, [...a, x], x];
const show = a => a.length + ":" + JSON.stringify(a);
let kept = [], h = 0;
function mix(s) { for (let i = 0; i < s.length; i++) h = (h * 31 + s.charCodeAt(i)) | 0; }
for (let k = 0; k < 600; k++) {
    const a = make(k % 40), b = make(k % 7), x = k;
    const all = [one(a, x), three(a, x), holes(a, x), two(a, b, x), obj(a, x), branch(a, x % 9), nested(b, x), one("ab\u{1f600}", x), one(new Set(b), x), one([], x)];
    all[0].push(k); all[4].length--; all[1][1000] = 1;
    if (k % 50 === 0) kept.push(all);
    for (const l of all) mix(show(l));
}
log(h, kept.length, kept.map(l => l.map(m => m.length).join()).join(" "));
for (const l of kept) for (const m of l) mix(show(m));
log(h, 3 in holes([1], 2), Object.keys(holes([1], 2)).join(), show(two([1, 2], [3], 4)), show(three([], 1)));
for (const n of [1, 7, 8, 9, 1016, 1020, 1023, 1024, 1025, 5000]) { const r = three(Array(n).fill(n), 1); log(n, r.length, r[n - 1], r[n], r[n + 1], r[n + 2], r[n + 3]); }
// a setter for an index is not asked: the elements are defined
Object.defineProperty(Array.prototype, 2, { set(v) { log("asked"); }, get() { return "proto"; }, configurable: true });
log(show(one([1, 2], 3)), show(three([1], 3)), show(holes([1], 2)));
delete Array.prototype[2];
Array.prototype[Symbol.iterator] = function* () { yield "own"; };
log(show(one([1, 2], 3)));
