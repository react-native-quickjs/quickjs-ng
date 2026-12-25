var TRAIN = false;
class Vec { constructor(x) { this.x = x; } add(o) { return new Vec(this.x + o.x); } dot(o) { return this.x * o.x; } toString() { return 'V' + this.x; } }
var a = new Vec(3), b = new Vec(4);
function total(n) { var s = 0, i; for (i = 0; i < n; i++) s += a.dot(b) + a.add(b).x; return s; }
var out = [], k, r = 0;
for (k = 0; k < 300; k++) r += total(200);
out.push('train ' + r);
globalThis.dump = out.join('\n');
globalThis.result = out.join('\n').length;
