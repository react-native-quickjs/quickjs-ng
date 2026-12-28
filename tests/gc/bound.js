// A runtime with a bound (JS_SetGCBound) stays near it, in every way to collect, while a long call without a pause makes garbage: a list from which the oldest object
// goes for each new one, so that all that is dead hangs from the first dead one.
// gc-run tests/gc/bound.js LIVE TIMES: how many objects live, and how many times as much as api-test.c allows may be in use on a slow or busy machine
const live = +scriptArgs[1], MB = 1 << 20;
let head = null, tail = null, most = 0;
function add(i) { const o = { a: i, prev: tail, next: null }; if (tail) tail.next = o; else head = o; tail = o; }
function drop() { const o = head; head = o.next; head.prev = null; const x = { o }; o.self = x; }
function run(n) { for (let i = 0; i < n; i++) { add(i); drop(); if ((i & 1023) === 0) most = Math.max(most, dom.heap()); } }
for (let i = 0; i < live; i++) add(i);
std.gc();
const base = dom.heap();
dom.bound(true);
run(live * 8 + 300000);
let n = 0;
for (let o = head; o; o = o.next) n++;
if (n !== live) throw Error(n + " objects live, not " + live);
if (most > (base * 3 + 40 * MB) * (+scriptArgs[2] || 1)) throw Error("in use " + (most / MB).toFixed(1) + " MB, live " + (base / MB).toFixed(1));
print("ok, in use " + (most / MB).toFixed(1) + " MB at most, live " + (base / MB).toFixed(1));
