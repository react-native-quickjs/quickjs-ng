// After collections in pieces, or the thread, were switched off, garbage in cycles is still collected, although the host gives no time and nothing was under way.
// gc-run tests/gc/switched-off.js pieces|thread|reader|busy 0, also with QJS_NONURSERY=1: then nothing that dies by its count brings a poll to the collector.
const how = scriptArgs[1], MB = 1e6;
function make(n) { for (let i = 0; i < n; i++) { const a = { x: null, y: null, z: null, w: null }, b = { x: a, y: null, z: null, w: null }; a.x = b; } }
dom.mode(1000, how !== "pieces");
if (how === "busy") make(300000);               // a search or a walk may be under way
if (how === "reader") dom.mode(-1, false);      // the pieces stay
else dom.mode(0, false);
let most = 0;
for (let i = 0; i < 30; i++) { make(50000); most = Math.max(most, dom.heap()); }
if (most > 100 * MB) throw Error("garbage is left: " + (most / MB).toFixed(1) + " MB in use");
if (how !== "reader" && dom.idle(1) !== -1) throw Error("the pieces are still on");
if (dom.reader(6, null, 0) !== -1) throw Error("the thread is still there");
print("ok, " + (most / MB).toFixed(1) + " MB at most");
