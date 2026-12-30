// A large structure full of cycles is dropped while the nursery is half full, and from then on the program makes next to nothing, but never rests: its memory comes back
// all the same, within a few seconds.
// gc-run tests/gc/ticker.js SECONDS TIMES, with QJS_GC_PIECES=1000; SECONDS: how long it may take; TIMES: so much more may be in use with a sanitizer
const MB = 1048576, seconds = +scriptArgs[1], times = +scriptArgs[2] || 1;
const node = (up, i) => { const o = { up, i, name: "n" + i, down: null }; if (up) up.down = o; return o; };
function screen(n) {
    const all = [];
    for (let i = 0; i < n; i++) { const top = node(null, i); let o = top; for (let k = 0; k < 7; k++) o = node(o, k); all.push(top); }
    return all;
}
let held = screen(30000), keep = [], ticks = 0, before = 0, end = 0;
function build() {              // more is made while it lives, so that it is old
    if (keep.push(screen(500)) > 8) keep.shift();
    if (++ticks < 40) { dom.idle(4); return os.setTimeout(build, 1); }
    before = dom.heap();
    held = null;
    keep = [];
    for (let i = 0; i < 3000; i++) keep.push({ i });
    end = Date.now() + seconds * 1000;
    os.setTimeout(tick, 5);
}
function tick() {
    keep[ticks++ % 3000] = { i: ticks };
    dom.idle(4);
    const h = dom.heap();
    if (h < before / 3 * times) return print("ok, " + (before / MB).toFixed(1) + " MB, then " + (h / MB).toFixed(1) + " MB after " + ((seconds * 1000 - (end - Date.now())) / 1000).toFixed(1) + " s");
    if (Date.now() > end) throw Error((h / MB).toFixed(1) + " MB of " + (before / MB).toFixed(1) + " MB are still in use");
    os.setTimeout(tick, 5);
}
os.setTimeout(build, 1);
