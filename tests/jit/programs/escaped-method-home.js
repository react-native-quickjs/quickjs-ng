var TRAIN = false;
class Vec { constructor(x) { this.x = x; } add(o) { return new Vec(this.x + o.x); } dot(o) { return this.x * o.x; } toString() { return 'V' + this.x; } }
var a = new Vec(3), b = new Vec(4);
function total(n) { var s = 0, i; for (i = 0; i < n; i++) s += a.dot(b) + a.add(b).x; return s; }
var out = [], k, r = 0;
for (k = 0; k < 300; k++) r += total(200);
out.push('train ' + r);
if (!TRAIN) {
  class Sub extends Vec { dot(o) { return super.dot(o) + 1; } add(o) { return super.add(o); } toString() { return 'S' + super.toString(); } }
  a = new Sub(5); b = new Sub(2);
  out.push(String(total(10)));
  out.push(String(a) + ' ' + String(a.add(b)));
}
globalThis.dump = out.join('\n');
globalThis.result = out.join('\n').length;
