var TRAIN = true; 
class P {
  #x; #y = 5;
  constructor(x) { this.#x = x; }
  #inc(d) { this.#x = (this.#x + d) | 0; return this.#y; }
  step(d) { return this.#inc(d) + this.#x; }
  get x() { return this.#x; }
}
class Q extends P { constructor(x) { super(x); this.e = 1; this.f = 2; } }
class Base { constructor(o) { return o; } }
class Stamp extends Base { #x = 1; #y = 2; #inc(d) { return d; } }
function drive(objs, n) {
  var i, h = 0;
  for (i = 0; i < n; i++) { var p = objs[i % objs.length]; h = (h + p.step(i & 7) + p.x) | 0; }
  return h;
}
var out = [], i, ps = [];
for (i = 0; i < 4; i++) ps.push(new P(i));
out.push('train ' + drive(ps, 4000));
if (!TRAIN) {
  function show(f) { try { return String(f()); } catch (e) { return 'E:' + e.name; } }
  out.push(show(function () { return drive(ps, 3000); }));
  out.push(show(function () { return drive([new Q(1), new Q(2), new P(3)], 3000); }));
  out.push(show(function () { return P.prototype.step.call({}, 1); }));
  out.push(show(function () { return P.prototype.step.call(new Stamp({}), 1); }));
  out.push(show(function () { return drive([new P(1), {}, new P(2)], 3000); }));
  out.push(show(function () { return drive([new P(1), new Proxy(new P(2), {})], 100); }));
  out.push(show(function () { return drive(ps, 3000); }));
}
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
