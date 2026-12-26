// {} in compiled code: objects that come to need more room than those before, that live long, and that die at once.
function fail(what) { throw new Error(what); }
function make(n, live) {
    const o = {};
    for (let i = 0; i < n; i++) o["p" + i] = i;
    if (live) live.push(o);
    return o;
}
function check(o, n) {
    let k = 0;
    for (const x in o) { if (x !== "p" + k || o[x] !== k) fail(x + " of " + n); k++; }
    if (k !== n) fail(k + " names and not " + n);
}
const kept = [];
for (const n of [0, 1, 3, 4, 5, 9, 14, 20, 31, 40, 2]) {
    for (let t = 0; t < 600; t++) check(make(n, null), n);
    for (let t = 0; t < 200; t++) check(make(n, kept), n);
}
let at = 0;
for (const n of [0, 1, 3, 4, 5, 9, 14, 20, 31, 40, 2]) for (let t = 0; t < 200; t++) check(kept[at++], n);
function pair(i) { const a = {}, b = {}; a.b = b; b.i = i; return a; }
let sum = 0;
for (let i = 0; i < 20000; i++) sum += pair(i).b.i;
if (sum !== 199990000) fail("sum " + sum);
print("ok");
