// After collections in pieces were switched off, garbage in cycles is still collected, although the host gives no time and nothing was under way.
// gc-run tests/gc/switched-off.js pieces|busy 0, also with QJS_NONURSERY=1: then nothing that dies by its count brings a poll to the collector.
const how = scriptArgs[1], MB = 1e6;
function make(n) { for (let i = 0; i < n; i++) { const a = { x: null, y: null, z: null, w: null }, b = { x: a, y: null, z: null, w: null }; a.x = b; } }
dom.mode(1000);
if (how === "busy") make(300000);               // a search may be under way
dom.mode(0);
let most = 0;
for (let i = 0; i < 30; i++) { make(50000); most = Math.max(most, dom.heap()); }
if (most > 100 * MB) throw Error("garbage is left: " + (most / MB).toFixed(1) + " MB in use");
let turns = 0;                                  // what is still open is ended by the next pieces
while (dom.idle(1) !== -1) if (++turns > 50) throw Error("the pieces are still on");
print("ok, " + (most / MB).toFixed(1) + " MB at most");
