// A program that makes garbage in cycles faster than it is found in pieces, or by the reader, does not use more and more memory; and one whose live part grows is
// not stopped for a collection of everything; and a few large blocks that live beside small garbage do not make the whole heap be searched all the time.
// gc-run tests/gc/keeps-up.js cycles|queue|grows|leaps|loads|typed|arrays|strings 0, with QJS_GC_PIECES=1000, with and without QJS_GC_THREAD=1. Needs a build with QJS_GC_TRACE.
// loads: with QJS_GC_READ_STALL=60 the heap can grow to five times and more between two rounds of the reader.
const what = scriptArgs[1], stops = () => dom.reader(8, null, 0);
function pair() { const a = { x: 1, y: null }, b = { x: 2, y: a }; a.y = b; return a; }
if (what === "cycles") {
    const N = 50000, ring = new Array(N).fill(null);        // about 10 MB live
    let i = 0;
    for (let k = 0; k < 20000000; k++) { ring[i] = pair(); i = (i + 1) % N; }
    const peak = Math.round(dom.peakKB() / 1024);
    print("peak " + peak + " MB, stops " + stops());
    if (peak > 700) throw Error("the garbage is not kept up with");
} else if (what === "queue") {
    let head = null, tail = null, peak = 0;                 // 2 MB live. What was taken out is garbage in a cycle and still names the next, so all garbage hangs on the oldest
    const put = i => { const o = { i, prev: tail, next: null }; if (tail) tail.next = o; else head = o; tail = o; };
    const take = () => { const o = head; head = o.next; head.prev = null; const x = { o }; o.self = x; };
    for (let i = 0; i < 20000; i++) put(i);
    for (let i = 0; i < 3000000; i++) { put(i); take(); if ((i & 1023) === 0) peak = Math.max(peak, dom.heap()); }
    print("at most " + Math.round(peak / 1048576) + " MB in use, stops " + stops());
    if (peak > 260 * 1048576) throw Error("the garbage is not kept up with");
} else if (what === "leaps") {
    const all = [];                                         // four times some 60 MB at once, which stay, and garbage in between
    for (let r = 0; r < 4; r++) {
        for (let k = 0; k < 350000; k++) all.push(pair());
        for (let k = 0; k < 1500000; k++) pair();
    }
    print("live " + all.length + " pairs, peak " + Math.round(dom.peakKB() / 1024) + " MB, stops " + stops());
    if (stops() !== 0) throw Error("it was stopped although what lives has grown");
} else if (what === "loads") {
    const all = [], ring = new Array(20000).fill(null), sizes = [];     // from 10 to some 300 MB that stay, and old garbage in cycles beside it
    let at = 0, last = -1;
    const junk = n => { for (let i = 0; i < n; i++) { ring[at] = pair(); at = (at + 1) % 20000; } };
    for (let k = 0; k < 50000; k++) all.push(pair());
    junk(200000);
    for (let k = 0; k < 1700000; k++) {
        all.push(pair());
        if (k % 8 === 0) junk(1);
        if (k % 1000 === 0 && dom.reader(3, null, 0) !== last) { last = dom.reader(3, null, 0); sizes.push(Math.round(dom.heap() / 1048576)); }
    }
    print("MB in use after each round of the reader: " + sizes.join(" ") + ", stops " + stops());
    if (stops() !== 0) throw Error("it was stopped although what lives has grown");
} else if (what === "typed" || what === "arrays" || what === "strings") {
    const live = [], ring = new Array(20000).fill(null);    // 50 to 100 MB in a hundred blocks
    for (let i = 0; i < 100; i++) live.push(what === "typed" ? new Float64Array(131072).fill(i) : what === "arrays" ? new Array(65536).fill(i + 0.5) : "x".repeat(1 << 20) + i);
    for (let k = 0; k < 3000000; k++) ring[k % 20000] = pair();
    const searches = dom.reader(9, null, 0);
    print(what + ": " + searches + " searches in pieces, stops " + stops());
    if (searches > 4) throw Error("the heap is searched too often");
    if (stops() !== 0) throw Error("it was stopped although little is garbage");
} else {
    const all = [];
    for (let k = 0; k < 1500000; k++) { all.push(pair()); if (k % 4 === 0) pair(); }
    print("live " + all.length + " pairs, peak " + Math.round(dom.peakKB() / 1024) + " MB, stops " + stops());
    if (stops() !== 0) throw Error("it was stopped although what lives has grown");
}
