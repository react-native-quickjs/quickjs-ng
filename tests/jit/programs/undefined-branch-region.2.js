var TRAIN = true; 
class Box { constructor(v) { this.v = v; } get(d) { if (d === undefined) d = 1; return this.v + d; } }
class Wide extends Box { get(d) { if (d !== undefined) return this.v - d; return this.v; } }
function clamp(a, lo, hi) { if (a === undefined) a = 0; if (lo === undefined) lo = 0; if (hi !== undefined) hi = hi; else hi = 5; return a < lo ? lo : a > hi ? hi : a; }
/* operands that can be undefined, null, a number or a string at the test */
function given(n, a, b, box) {
  var s = 0, i, x, y;
  for (i = 0; i < n; i++) {
    x = i % 7 === 0 ? a : i; y = new Box(i);
    s += clamp(x, b, 900) + box.get(x) + y.get(b) + y.v;
    if (x !== undefined && b === undefined) s += 0.5;
    while (x === undefined) { x = b; s += 2; if (b === undefined) break; }
  }
  return s;
}
var out = [], i, a = 0, boxes = [new Box(3), new Wide(4)];
for (i = 0; i < 60; i++) a = (a + given(1000, 2, 3, boxes[i & 1]) + given(1000, undefined, undefined, boxes[i & 1])) | 0;
out.push("train " + a);
if (!TRAIN) {
  var tr = function (f) { try { return String(f()); } catch (e) { return "throws " + e.constructor.name; } };
  [undefined, null, 1.5, "7", -0, NaN, {}, true, Symbol.iterator, 5n].forEach(function (v) {
    boxes.forEach(function (o) { out.push(tr(() => given(60, v, v, o)) + " " + tr(() => given(60, 1, v, o)) + " " + tr(() => given(60, v, 1, o))); });
  });
}
globalThis.result = out.join("\n");
