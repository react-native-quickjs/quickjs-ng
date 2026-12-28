// Collections in pieces and the search near suspects are switched on and off while suspects wait and searches are under way: what is in use stays as it is,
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
const modes = [[1000, 1], [0, 0], [100, 1], [0, 1], [50, 0], [50, 1], [1000, 0], [20, 1], [0, 0]];
let first = 0;
const thread = dom.reader(6, null, 0) >= 0;         // it needs the pieces: they cannot be switched off then
for (let k = 0; k < 90; k++) {
    const [us, local] = modes[k % modes.length], r = dom.mode(us, local);
    if (r !== (us === 0 && local && !thread ? -1 : 0)) throw Error("mode " + us + " " + local + " gave " + r);
    work(k);
    if (k % 9 === 8) {                              // all is off
        std.gc();
        const size = dom.heap();
        first ||= size;
        if (size > first * 1.5 + 1e6) throw Error("memory grows: " + first + " " + size);
    }
}
print("ok");
