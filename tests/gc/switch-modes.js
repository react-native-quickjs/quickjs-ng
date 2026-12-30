// Collections in pieces are switched on and off while searches are under way: what is in use stays as it is, and memory does not grow. Run it with gc-run: gc-run switch-modes.js x 0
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
const modes = [1000, 0, 100, 0, 50, 300, 1000, 20, 50, 0, 300, 0];
let first = 0;
for (let k = 0; k < 120; k++) {
    const us = modes[k % modes.length], r = dom.mode(us);
    if (r !== 0) throw Error("mode " + us + " gave " + r);
    work(k);
    if (k % 12 === 11) {                            // all is off
        std.gc();
        const size = dom.heap();
        first ||= size;
        if (size > first * 1.5 + 1e6) throw Error("memory grows: " + first + " " + size);
    }
}
// and very often, in the middle of whatever is under way
dom.mode(50);
for (let k = 0; k < 3000; k++) {
    const x = k * 2654435761 >>> 0;
    if (x % 3 !== 2) dom.mode([0, 50, 300, 20][(x >>> 8) % 4]);
    for (let i = 0; i < 300; i++) { const a = { i }, b = { a }; a.b = b; const c = kept[i % 500]; if (c && c.id !== i % 500) throw Error("what is in use was changed"); }
    if (k % 7 === 0) dom.idle(0.05);
}
// they end without anything to wait for
dom.mode(50); work(0);
dom.mode(0);
let n = 0;
while (dom.idle(1) !== -1 && ++n < 100000);
if (n === 100000) throw Error("the pieces have not ended");
print("ok");
