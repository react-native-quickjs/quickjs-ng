var TRAIN = false;
var hook = null;
function P(x) { this.x = x; this.y = 2; }
P.prototype.id = function () { return this.y; };
function accessor(name, get) { Object.defineProperty(P.prototype, name, { get: get, configurable: true }); }
accessor("dbl", function () { return this.x * 2; });
accessor("own", function () { return this.x; });
accessor("sum", function () { let s = 0; for (let i = 0; i < 3; i++) s += this.x + i; return s; });
class C { constructor(v) { this.v = v; } get big() { return this.v > 2 ? this.v : 0; } get plain() { return this.v; } }
function reads(p, n) { let s = 0; for (let j = 0; j < n; j++) { s = (s + p.dbl + p.id()) | 0; s = (s + p.own) | 0; s = (s + p.sum) | 0; } return s; }
function hooked(p, n) { let s = 0; for (let j = 0; j < n; j++) { s = (s + p.dbl + p.own + p.sum) | 0; if (hook !== null && j === 500) hook(); } return s; }
function classes(c, n) { let s = 0; for (let j = 0; j < n; j++) { s = (s + c.big + c.plain) | 0; if (hook !== null && j === 700) hook(); } return s; }
const out = [], p = new P(5), c = new C(7);
for (let k = 0; k < 30; k++) out.push(reads(p, 1000), hooked(p, 1000), classes(c, 1000));
if (!TRAIN) {
  const redo = (o, name, get) => Object.defineProperty(o, name, { get: get });
  redo(P.prototype, "dbl", function () { return 31; }); out.push(reads(p, 1000));
  redo(P.prototype, "own", function () { return this.y; }); out.push(reads(p, 1000));
  redo(P.prototype, "sum", function () { return this.x - 1; }); out.push(reads(p, 1000), hooked(p, 1000));
  hook = function () { redo(P.prototype, "dbl", function () { return this.x * 3; }); redo(P.prototype, "own", function () { return -1; }); };
  out.push(hooked(p, 1000), hooked(p, 1000));
  hook = function () { redo(C.prototype, "big", function () { return 1; }); redo(C.prototype, "plain", function () { return this.v * 5; }); };
  out.push(classes(c, 1000), classes(c, 1000));
  hook = null;
  // only the setter is new, then the getter is taken away
  Object.defineProperty(P.prototype, "own", { set: function (v) { this.y = v; } }); p.own = 9; out.push(reads(p, 1000));
  redo(P.prototype, "own", undefined); out.push(String(p.own), reads(p, 1000));
}
globalThis.result = out.join(" ");
