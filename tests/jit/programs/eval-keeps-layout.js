var TRAIN = false;
function P(x, y) { this.x = x; this.y = y; this.n = 0; }
P.prototype.step = function (d) { this.n = this.n + 1; this.x = this.x + d; return this.x * this.y + this.n; };
function Q(a) { this.a = a; this.b = 1; }
Q.prototype.get = function () { this.b = this.b + 1; return this.a + this.b; };
function run(ps, qs, n) { var s = 0; for (var i = 0; i < n; i++) { s += ps[i % ps.length].step(1) + qs[i % qs.length].get(); s = s % 1000003; } return s; }
function make() { return [[new P(1, 2), new P(3, 4)], [new Q(5), new Q(6)]]; }
var out = [], t = 0, m = make();
for (var r = 0; r < 300; r++) { t += run(m[0], m[1], 40); if (r % 10 === 0) m = make(); }
out.push('train ' + t);
if (!TRAIN) {
  var fill = Function('o', 'k', 'v', 'o[k] = v; delete o.zz; return o;');
  out.push('filled ' + JSON.stringify(fill({}, 'q', 3)));
  var each = Function('ps', 'qs', 'var s = 0; for (var i = 0; i < 3000; i++) s = (s + ps[i & 1].step(1) + qs[i & 1].get()) % 1000003; return s;');
  t += each(m[0], m[1]);
  out.push('hot ' + t);
  (0, eval)(`
var old = make();
fill(P, 'prototype', { step: function (d) { return d * 1000; } }); m = make(); out.push('replaced ' + run(m[0], m[1], 9) + ' ' + run(old[0], old[1], 9));
Object.defineProperty(Q, 'prototype', { value: { get: function () { return 7; } } }); m = make(); out.push('redefined ' + run(m[0], m[1], 9) + ' ' + run(old[0], old[1], 9));
fill(Object.getPrototypeOf(old[0][0]), 'step', function () { return 5; }); out.push('method ' + run(old[0], old[1], 9));
out.push('kinds ' + (m[0][0] instanceof P) + ' ' + (old[0][0] instanceof P) + ' ' + (old[1][0] instanceof Q));
`);
}
globalThis.result = out.join('\n');
