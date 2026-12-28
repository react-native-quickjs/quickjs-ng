// A program that makes garbage in cycles faster than it is found in pieces, or by the reader, does not use more and more memory; and one whose live part grows is
// not stopped for a collection of everything.
// gc-run tests/gc/keeps-up.js cycles|grows|leaps 0, with QJS_GC_PIECES=1000 and QJS_GC_LOCAL=1, or QJS_GC_THREAD=25 QJS_GC_READ_MB=1. Needs a build with QJS_GC_TRACE.
const what = scriptArgs[1], stops = () => dom.reader(8, null, 0);
function pair() { const a = { x: 1, y: null }, b = { x: 2, y: a }; a.y = b; return a; }
if (what === "cycles") {
    const N = 50000, ring = new Array(N).fill(null);        // about 10 MB live
    let i = 0;
    for (let k = 0; k < 20000000; k++) { ring[i] = pair(); i = (i + 1) % N; }
    const peak = Math.round(dom.peakKB() / 1024);
    print("peak " + peak + " MB, stops " + stops());
    if (peak > 700) throw Error("the garbage is not kept up with");
} else if (what === "leaps") {
    const all = [];                                         // four times some 60 MB at once, which stay, and garbage in between
    for (let r = 0; r < 4; r++) {
        for (let k = 0; k < 350000; k++) all.push(pair());
        for (let k = 0; k < 1500000; k++) pair();
    }
    print("live " + all.length + " pairs, peak " + Math.round(dom.peakKB() / 1024) + " MB, stops " + stops());
    if (stops() !== 0) throw Error("it was stopped although what lives has grown");
} else {
    const all = [];
    for (let k = 0; k < 1500000; k++) { all.push(pair()); if (k % 4 === 0) pair(); }
    print("live " + all.length + " pairs, peak " + Math.round(dom.peakKB() / 1024) + " MB, stops " + stops());
    if (stops() !== 0) throw Error("it was stopped although what lives has grown");
}
