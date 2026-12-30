// A program that replaces large arrays all the time: they are freed as fast as they are made, few objects as they are, and its garbage in cycles is found all the same.
// gc-run tests/gc/replaced-all-the-time.js free|limit|arrays TIMES, with QJS_GC_PIECES=1000; `arrays`: without cycles
// TIMES: so much more may be in use with a sanitizer
const MB = 1 << 20, rest = [], o = {}, big = [];
for (let i = 0; i < 250000; i++) rest.push({ i, next: rest[i - 1] });
const make = () => { const a = []; for (let i = 0; i < 131072; i++) a.push(o); return a; };
for (let i = 0; i < 8; i++) big.push(make());
std.gc();
const base = dom.heap();
if (scriptArgs[1] === "limit") dom.limit(base * 3);
let most = 0;
for (let k = 0; k < (+scriptArgs[2] > 1 ? 500 : 2500); k++) {
    big[k % 8] = make();
    if (k % 10 === 0 && scriptArgs[1] !== "arrays") {                         // one ring, too large to be looked at in one stop
        const first = { next: null }; let last = first;
        for (let i = 0; i < 12000; i++) last = { next: last };
        first.next = last;
    }
    const h = dom.heap(); if (h > most) most = h;
}
if (most > (base * 2 + 32 * MB) * (+scriptArgs[2] || 1)) throw Error("in use " + (most / MB).toFixed(1) + " MB, at the begin " + (base / MB).toFixed(1));
print("ok, in use " + (most / MB).toFixed(1) + " MB at most, at the begin " + (base / MB).toFixed(1));
