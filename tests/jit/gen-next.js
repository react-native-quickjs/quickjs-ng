// `next` of generators in hot code: values in and out, the end, errors, `yield*`, results that are kept, other iterators at the same place.
const out = typeof print === "function" ? print : console.log;
function check(a, b, w) { if (a !== b) throw Error(w + ": " + String(a) + " instead of " + String(b)); }
function* count(n) { for (let i = 0; i < n; i++) yield i; return "end"; }
function sum(it) { let s = 0, r; while (!(r = it.next()).done) s = (s + r.value) | 0; return s + ":" + r.value; }
for (let i = 0; i < 300; i++) check(sum(count(i)), (i * (i - 1) / 2) + ":end", "sum");
check(sum(count(100000)), ((100000 * 99999 / 2) | 0) + ":end", "long");
function* echo() { let got = 0, all = ""; while (got !== "stop") { got = yield all; all = typeof got + String(got).length; } return { all }; }
function talk(g, n) { let r = g.next(), l = 0; for (let i = 0; i < n; i++) { r = g.next(i % 3 ? "x" + i : { toString() { return "" + i; } }); l += r.value.length; } r = g.next("stop"); return [l, r.done, r.value.all, g.next().value, g.next().done].join(); }
const want = talk(echo(), 50); for (let i = 0; i < 2000; i++) check(talk(echo(), 50), want, "talk");
const kept = []; function keep(it) { for (let i = 0; i < 40; i++) { const r = it.next(); if (i % 7 === 0) kept.push(r); } } for (let i = 0; i < 500; i++) keep(count(30));
kept.forEach((r, i) => { const k = i % 6 * 7; check(r.done, k >= 30, "kept done"); check(r.value, k < 30 ? k : undefined, "kept value"); check(Object.keys(r).join(), "value,done", "keys"); check(Object.getPrototypeOf(r), Object.prototype, "prototype"); });
kept[0].value = "own"; check(kept[6].value, 0, "each its own");
function* thrower(n) { for (let i = 0; i < n; i++) yield i; throw Error("at " + n); }
let errs = 0; for (let i = 0; i < 2000; i++) { try { sum(thrower(i % 50)); } catch (e) { check(e.message, "at " + i % 50, "message"); errs++; } } check(errs, 2000, "errors");
const special = { get value() { return 5; }, get done() { return this.n-- <= 0; }, n: 3, extra: 1 };
function* star(o) { yield 1; yield* { [Symbol.iterator]() { return { next() { return o; } }; } }; yield 2; }
function firsts(g, n) { const l = []; for (let i = 0; i < n; i++) l.push(g.next()); return l; }
for (let i = 0; i < 1000; i++) firsts(count(10), 5);
for (let i = 0; i < 300; i++) { special.n = 3; const l = firsts(star(special), 6); check(l[1], special, "the inner result itself"); check(l[0].value + "," + l[4].value + "," + l[5].done, "1,2,true", "around it"); }
function any(it) { let n = 0; for (let i = 0; i < 5; i++) { const r = it.next(); if (!r.done) n += r.value; } return n; }
for (let i = 0; i < 3000; i++) { check(any(count(4)), 6, "generator"); if (i > 1000) { check(any([1, 2][Symbol.iterator]()), 3, "array"); check(any({ next() { return { done: false, value: 2 }; } }), 10, "object"); } }
let self; function* inner() { try { self.next(); } catch (e) { yield e.name; } } for (let i = 0; i < 300; i++) { self = inner(); check(self.next().value, "TypeError", "running"); }
let bad = ""; try { any({ next: count(1).next }); } catch (e) { bad = e.name; } check(bad, "TypeError", "not a generator");
for (let i = 0; i < 300; i++) { const g = count(5); g.next(); check(g.return(7).value, 7, "return"); check(sum(g), "0:undefined", "after return"); }
out("ok");
