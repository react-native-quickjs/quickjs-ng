var TRAIN = false;
var N = {};
(function () {
  function Vec() { Vec.Vec.apply(this, arguments); this.constructor === Vec && this.Vec.apply(this, arguments); }
  function Pair() { Pair.Pair.apply(this, arguments); this.constructor === Pair && this.Pair.apply(this, arguments); }
  N.Vec = Vec; N.Pair = Pair;
})();
N.Vec.Vec = function () {};
N.Vec.prototype.Vec = function (a, b) { if (a === undefined) a = 0; if (b === undefined) b = 0; this.x = a; this.y = b; };
N.Pair.Pair = function () {};
N.Pair.prototype.Pair = function (p, q) { if (q === undefined) q = { v: 1 }; if (p === undefined) p = new N.Vec(q.v); this.p = p; this.q = q; };
function work(n) {
  var s = 0;
  for (var i = 0; i < n; i++) {
    var a = new N.Vec(i, 2), b = new N.Vec(), c = new N.Vec(i), d = new N.Pair(), e = new N.Pair(a), f = new N.Pair(b, { v: i });
    s += a.x + a.y + b.x + b.y + c.x + c.y + d.p.x + d.q.v + e.p.x + e.q.v + f.p.y + f.q.v;
  }
  return s;
}
var t = 0, out = [];
for (var r = 0; r < 400; r++) t += work(20);
out.push('train ' + t);
if (!TRAIN) (0, eval)(`
var show = function (o) { return Object.keys(o).map(function (k) { var v = o[k]; return k + '=' + (v && typeof v === 'object' ? '{' + show(v) + '}' : String(v)); }).join(','); };
/* objects a missing parameter is given stay alive through collections */
var kept = [];
for (var r = 0; r < 3000; r++) { kept.push(new N.Pair()); if (kept.length > 200) kept = kept.slice(150); }
var ks = 0; for (var r = 0; r < kept.length; r++) ks += kept[r].p.x + kept[r].q.v;
out.push('kept ' + kept.length + ' ' + ks);
out.push('counts ' + [show(new N.Vec()), show(new N.Vec(1)), show(new N.Vec(1, 2)), show(new N.Vec(1, 2, 3)), show(new N.Vec(undefined, 'q'))].join(' | '));
/* the wrapper as a plain call: another constructor, a primitive, nothing */
var plain = {}; N.Vec.call(plain, 5, 6); out.push('plain ' + show(plain));
var made = { constructor: N.Vec, Vec: N.Vec.prototype.Vec }; N.Vec.call(made, 5); out.push('made ' + show({ x: made.x, y: made.y }));
var prim = ''; [7, 'str', true, null, undefined].forEach(function (v) { try { prim += String(N.Vec.call(v, 1)) + ';'; } catch (e) { prim += e.name + ';'; } }); out.push('prim ' + prim);
/* a subclass: this.constructor is not the wrapper */
var Sub = function () { N.Vec.apply(this, arguments); this.z = arguments.length; }; Sub.prototype = Object.create(N.Vec.prototype); Sub.prototype.constructor = Sub;
out.push('sub ' + show(new Sub(1, 2)) + ' ' + show(new Sub()));
/* a replaced initialiser that reads its arguments, then one with more parameters, then a builtin */
var old = N.Vec.prototype.Vec;
N.Vec.prototype.Vec = function (a, b) { this.n = arguments.length; this.last = arguments[arguments.length - 1]; this.has = 1 in arguments; };
out.push('args ' + show(new N.Vec()) + ' | ' + show(new N.Vec(4)) + ' | ' + show(new N.Vec(4, 5, 6)) + ' ' + work(3));
N.Vec.prototype.Vec = function (a, b, c, d) { this.x = a; this.y = b; this.s = String(c) + String(d); };
out.push('more ' + show(new N.Vec(1)) + ' | ' + show(new N.Vec(1, 2, 3, 4, 5)));
N.Vec.prototype.Vec = Math.max; out.push('builtin ' + show(new N.Vec(1, 2)));
N.Vec.prototype.Vec = 5; try { new N.Vec(1); } catch (e) { out.push('nofn ' + e.name); }
N.Vec.prototype.Vec = function (a) { if (a === 3) throw new Error('boom' + arguments.length); this.x = a; this.y = 0; };
var th = ''; for (var r = 0; r < 5; r++) { try { th += new N.Vec(r).x; } catch (e) { th += e.message; } } out.push('throw ' + th);
N.Vec.prototype.Vec = old;
/* apply replaced on the initialiser: an own property, then gone */
var calls = 0; old.apply = function (o, a) { calls++; o.x = a.length; o.y = -1; };
out.push('ownapply ' + show(new N.Vec(1, 2, 3)) + ' ' + calls); delete old.apply;
/* accessors on the prototype, read between the two calls */
Object.defineProperty(N.Pair.prototype, 'constructor', { configurable: true, get: function () { calls++; return this.p ? null : N.Pair; } });
out.push('getter ' + show(new N.Pair(1, 2)) + ' ' + calls);
Object.defineProperty(N.Pair.prototype, 'constructor', { configurable: true, get: function () { throw new Error('ctor'); } });
try { new N.Pair(1); } catch (e) { out.push('getthrow ' + e.message); }
Object.defineProperty(N.Pair.prototype, 'constructor', { configurable: true, writable: true, value: N.Pair });
out.push('after ' + work(25));
`);
globalThis.result = out.join('\n');
