var TRAIN = true; 
globalThis.gx = 0; globalThis.gy = 0; var out = [];
function w(n) { for (var i = 0; i < n; i++) { gx = gx + 1; gy = i; } return gx + ":" + gy; }
function ws(n) { "use strict"; try { for (var i = 0; i < n; i++) gx = i; return "ok:" + gx; } catch (e) { return e.name; } }
for (var k = 0; k < 300; k++) { w(10); ws(10); }
if (!TRAIN) {
  gx = 0; out.push(w(100));
  Object.defineProperty(globalThis, "gx", { writable: false }); out.push(w(5), ws(5));
  Object.defineProperty(globalThis, "gx", { writable: true }); gx = 7; out.push(w(5), ws(5));
  delete globalThis.gy; out.push(w(3), typeof globalThis.gy, gy);
  var seen = 0; Object.defineProperty(globalThis, "gy", { configurable: true, get: function () { return -1; }, set: function (v) { seen += v; } });
  out.push(w(4), seen);
  delete globalThis.gy; globalThis.gy = 5; out.push(w(2));
  Object.freeze(globalThis); out.push(w(2), ws(2));
}
print(out.join(","));
