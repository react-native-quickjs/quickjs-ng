// Handlers that are made all the time and never called, beside others that are called much later: such functions, their variables and all that they name go
// with the nursery when nobody has them any more, and stay as they are while somebody does.
// gc-run tests/gc/never-called.js ROUNDS TIMES, with QJS_GC_PIECES=1000; TIMES: so much more may be in use with a sanitizer
const rounds = +scriptArgs[1], MB = 1048576, slots = 3000, live = new Array(slots).fill(null);
function make(i) {
    const a = { i, peer: null, text: "handler " + i, run: null, add: null, never: null, late: null }, b = { i: -i, peer: a, run: null };
    let count = i, big = [i, i + 1, i + 2, i + 3];
    a.peer = b;
    b.run = () => a.i + count + big[3];         // a cycle through a function that hardly anyone calls
    a.add = (n) => { count += n; };             // and one that shares a variable with it
    a.run = function () { return b.run; };
    a.never = (e) => { a.text = e; count = 0; };    // never called
    a.late = () => [a, b, count];               // called at the end only
    return a;
}
function check(v) {
    const a = v.a, i = v.i;
    a.add(5);
    if (a.run()() !== i + (i + 5) + (i + 3) || a.text !== "handler " + i || a.peer.peer !== a) throw Error("number " + i + " is not what it was");
    a.add(-5);
}
let seed = 1, most = 0, base = 0;
for (let i = 0; i < rounds; i++) {
    seed = (seed * 16807) % 2147483647;
    make(i);                                    // dropped at once
    if (i % 3 === 0) live[seed % slots] = { i, a: make(i) };
    if (i % 1000 === 999) { const v = live[seed % slots]; if (v) check(v); }
    if (i % 64 === 0) { const h = dom.heap(); if (h > most) most = h; }
}
for (const v of live) if (v) { check(v); const [a, b, n] = v.a.late(); if (a !== v.a || b !== a.peer || n !== v.i) throw Error("number " + v.i + " is not what it was at the end"); }
const limit = 120 * MB * (+scriptArgs[2] || 1);
if (most > limit) throw Error("in use " + (most / MB).toFixed(1) + " MB");
print("ok, in use " + (most / MB).toFixed(1) + " MB at most");
