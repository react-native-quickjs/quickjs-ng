// Code that was made too early, or that came to a place no run had come to, stays in use until the code that replaces it is there. Frames are still in the old one
// then: they go on, they leave it at other places, throw through it, and call the function again, which runs the new one.
let out = [];
function rare(x) { return x % 7 === 3 ? { v: x } : x; }
function work(n, f, deep) {
    let sum = 0, last = null;
    for (let i = 0; i < n; i++) {
        sum = (sum + (i ^ f)) | 0;
        if (deep && i === n >> 1) sum = (sum + work(n, f + 1, deep - 1)) | 0;       // this frame waits while the function is made again
        if (f > 40 && i === f) last = rare(i);                                      // a place that is reached late
        if (f > 60 && i === n - 1) sum += 0.5;                                      // and another kind of number
    }
    const r = rare(sum | 0);                                                        // never seen while the first loop runs
    if (f === 75) throw new RangeError("at " + f);
    return (typeof r === "object" ? r.v : r) + (last && last.v ? last.v : 0) | 0;
}
let sum = 0;
for (let f = 0; f < 90; f++) {
    try { sum = (sum * 31 + work(3000, f, f % 5 === 4 ? 2 : 0)) | 0; }
    catch (e) { out.push(e.message); }
    if (f % 10 === 9) out.push(sum);
}
// a generator and a method, each with a frame that lives across many calls of the others
function* steps(n) { let s = 0; for (let i = 0; i < n; i++) { s = (s + work(300, i % 50, 0)) | 0; if (i % 100 === 99) yield s; } return s; }
const a = steps(1000), b = steps(900);
for (let k = 0; k < 12; k++) out.push(a.next().value, b.next().value);
print(out.join(" "));
