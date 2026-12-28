// Collections in pieces and the thread that reads the heap are switched on and off while suspects wait and searches and walks are under way: what is in use stays as it is,
// and memory does not grow. Run it with gc-run: gc-run switch-modes.js x 0
const kept = [];
function work(k) {
    for (let i = 0; i < 6000; i++) {
        const a = { i, k }, b = { a, list: [a, () => a] };
        a.b = b;                                    // garbage in a cycle
        const c = kept[i % 500];
        if (c) { c.self.other = b; c.self.other = null; if (c.id !== i % 500) throw Error("what is in use was changed"); }
        if (i % 7 === 0) { const n = { id: i % 500, k }; n.self = n; kept[i % 500] = n; }
    }
}
const can = dom.mode(-1, true) === 0;               // there is no such thread on every system
dom.mode(-1, false);
const modes = [[1000, 0], [0, 0], [100, 1], [0, 1], [50, 0], [50, 1], [1000, 1], [20, 0], [20, 1], [0, 1], [300, 1], [0, 0]];
let first = 0;
for (let k = 0; k < 120; k++) {
    const [us, thread] = modes[k % modes.length], r = dom.mode(us, !!thread);
    if (r !== (thread && !can ? -1 : 0)) throw Error("mode " + us + " " + thread + " gave " + r);
    work(k);
    if (k % 12 === 11) {                            // all is off
        std.gc();
        const size = dom.heap();
        first ||= size;
        if (size > first * 1.5 + 1e6) throw Error("memory grows: " + first + " " + size);
    }
}
// and very often, in the middle of whatever is under way
dom.mode(50, false);
for (let k = 0; k < 3000; k++) {
    const x = k * 2654435761 >>> 0;
    if (x % 3 === 0) dom.mode(-1, (x >>> 8) % 2 === 0);
    else if (x % 3 === 1) dom.mode((x >>> 8) % 4 === 0 ? 0 : 50, undefined);
    for (let i = 0; i < 300; i++) { const a = { i }, b = { a }; a.b = b; const c = kept[i % 500]; if (c && c.id !== i % 500) throw Error("what is in use was changed"); }
    if (k % 7 === 0) dom.idle(0.05);
}
// it goes when it is not wanted, and the pieces after it, without anything to wait for
dom.mode(50, true); work(0);
dom.mode(0, false);
let n = 0;
while (dom.idle(1) !== -1 && ++n < 100000);
if (n === 100000 || dom.reader(6, null, 0) !== -1) throw Error("the reader has not gone");
print("ok");
