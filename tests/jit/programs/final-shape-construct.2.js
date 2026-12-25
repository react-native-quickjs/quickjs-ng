var TRAIN = false;
var lib = {};
(function () {
  class Position { constructor(line, col) { this.line = line; this.column = col; } }
  lib.Position = Position;
  class Span { constructor(start, end) { this.start = start; this.end = end; } }
  lib.Span = Span;
})();
var M = (function () {
  const Position = lib.Position, Span = lib.Span;
  class Node {
    constructor(p, pos, loc) {
      this.type = ""; this.start = pos; this.end = 0; this.loc = new Span(loc);
      if (p && p.ranges) this.range = [pos, 0];
      if (p && p.file) this.loc.file = p.file;
    }
  }
  class Some { constructor(k, v) { this.a = k; if (k & 1) this.b = v; this.c = v + 1; if (k & 2) this.d = k; } }
  class Either { constructor(k, v) { if (k & 1) { this.x = v; this.y = k; } else { this.y = k; this.x = v; } } }
  class Early { constructor(k, v) { this.m = k; if (k % 3 === 0) return; this.n = v; } }
  function pos(l, c) { return new Position(l, c); }
  function node(p, i) { return new Node(p, i, pos(i, i + 1)); }
  function some(k, v) { return new Some(k, v); }
  function either(k, v) { return new Either(k, v); }
  function early(k, v) { return new Early(k, v); }
  return { pos: pos, node: node, some: some, either: either, early: early, Position: Position, Node: Node, Some: Some };
})();
function sum(n, p) {
  var s = 0, i, o;
  for (i = 0; i < n; i++) {
    o = M.node(p, i); s = (s + o.start + o.end + o.loc.start.line + o.loc.start.column) | 0;
    o = M.some(i, i * 2); s = (s + o.a + o.c) | 0; if ("b" in o) s++; if (o.hasOwnProperty("d")) s += 2;
    o = M.either(i, 7); s = (s + o.x * 2 + o.y) | 0;
    o = M.early(i, 5); s = (s + o.m) | 0; if ("n" in o) s += 3;
  }
  return s;
}
var out = [], i, a = 0, plain = { ranges: false, file: "" };
for (i = 0; i < 40; i++) a = (a + sum(1000, plain)) | 0;
out.push("train " + a);
if (!TRAIN) {
  var tr = function (f) { try { return String(f()); } catch (e) { return "throws " + e.constructor.name + " " + e.message; } };
  var show = function (o) { return JSON.stringify(o) + Object.keys(o); };
  for (i = 0; i < 8; i++) out.push(show(M.some(i, i)) + show(M.either(i, i)) + show(M.early(i, i)) + show(M.node(plain, i)));
  out.push(show(M.node({ ranges: true, file: "f.js" }, 3)) + show(M.node({ ranges: true }, 4)) + show(M.node(null, 5)));
  Object.freeze(M.Position.prototype); out.push(show(M.pos(1, 2)));
  Object.defineProperty(M.Some.prototype, "c", { set(v) { out.push("set c " + v); }, get() { return 9; }, configurable: true });
  out.push(tr(() => show(M.some(3, 4)) + M.some(1, 1).c) + tr(() => sum(5, plain)));
  delete M.Some.prototype.c; out.push(tr(() => show(M.some(3, 4))));
  Object.defineProperty(M.Node.prototype, "end", { value: 1, writable: false, configurable: true });
  out.push(tr(() => show(M.node(plain, 6)))); delete M.Node.prototype.end;
  Object.defineProperty(Object.prototype, "line", { set(v) { out.push("set line " + v); }, configurable: true });
  out.push(tr(() => show(M.pos(5, 6)))); delete Object.prototype.line;
  out.push(tr(() => show(M.pos(7, 8))) + tr(() => sum(50, plain)) + tr(() => sum(20, { ranges: true, file: "g" })));
}
globalThis.result = out.join("\n");
