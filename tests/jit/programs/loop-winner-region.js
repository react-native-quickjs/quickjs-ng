var TRAIN = false;
function Col(r, g, b) { this.r = r; this.g = g; this.b = b; }
function Inf() { this.col = new Col(0, 0, 0); }
Inf.prototype.hit = 0; Inf.prototype.dist = 0; Inf.prototype.tag = 0; Inf.prototype.hits = 0; Inf.prototype.p1 = 0;
function Sh(k) { this.k = k; }
Sh.prototype.isect = function (ray) { var i = new Inf(); i.hit = 0; i.dist = 0; i.tag = 0; if (ray > this.k) { i.hit = 1; i.dist = ray - this.k; i.col = new Col(ray, this.k, 1); i.tag = this.k; } return i; };
function Eng() {}
var E = new Eng();
Eng.prototype.test = function (ray, shapes, excl) {
  var hits = 0, best = new Inf();
  best.hit = 0; best.dist = 2000; best.tag = 0;
  for (var i = 0; i < shapes.length; i++) {
    var s = shapes[i];
    if (s !== excl) {
      var info = s.isect(ray);
      if (info.hit && info.dist >= 0 && info.dist < best.dist) { best = info; hits++; }
    }
  }
  best.hits = hits;
  return best;
};
function use(ray, shapes) { var r = E.test(ray, shapes, null); return r.hit * 3 + r.dist + r.col.r + r.col.g + r.tag + r.hits; }
var sh = [new Sh(1), new Sh(5), new Sh(3), new Sh(9)], t = 0, out = [];
for (var r = 0; r < 4000; r++) { t += use(r % 12, sh); t += use(0, sh); }
out.push('train ' + t);
/* the edits are code the program makes at run time: the analysis of the program does not see them */
if (!TRAIN) (0, eval)(`/* results kept alive across later calls */
var kept = [];
for (var r = 0; r < 50; r++) kept.push(E.test(r % 11, sh, null));
var ks = 0; for (var r = 0; r < kept.length; r++) ks += kept[r].dist + kept[r].col.r + kept[r].hits;
out.push('kept ' + ks + ' ' + (kept[3] !== kept[4]));
/* an exclusion and a shape set with no hit */
out.push('excl ' + E.test(10, sh, sh[0]).dist + ' ' + E.test(0, sh, null).dist);
/* a shape whose Inf has more fields than the accumulator's block holds */
var Big = function (k) { this.k = k; }
Big.prototype.isect = function (ray) { var i = new Inf(); i.a1 = 1; i.a2 = 2; i.a3 = 3; i.a4 = 4; i.a5 = 5; i.a6 = 6; i.a7 = 7; i.a8 = 8; i.a9 = 9; i.a10 = 10; i.a11 = 11; i.a12 = 12; i.a13 = 13; i.a14 = 14; i.a15 = 15; i.a16 = 16; i.a17 = 17; i.hit = 1; i.dist = ray + this.k; return i; };
var shb = [new Sh(1), new Big(0.5), new Sh(3)];
var bb = E.test(4, shb, null);
out.push('big ' + bb.dist + ' ' + bb.a17 + ' ' + bb.hits + ' ' + Object.keys(bb).length);
for (var r = 0; r < 300; r++) bb = E.test(r % 7, shb, null);
out.push('big2 ' + bb.dist + ' ' + bb.a17);
/* a shape whose isect throws in the middle of the loop */
var Thr = function (k) { this.k = k; }
Thr.prototype.isect = function (ray) { if (ray === 6) throw new Error('boom'); return new Inf(); };
var sht = [new Sh(1), new Thr(2), new Sh(3)];
var th = 0;
for (var r = 0; r < 12; r++) { try { th += use(r, sht); } catch (e) { th += 1000; } }
out.push('thr ' + th);
/* a string operand and a different class */
var Odd = function (k) { this.q = 1; this.k = k; }
Odd.prototype.isect = function (ray) { var i = new Inf(); i.hit = 1; i.dist = '3' + this.k; return i; };
out.push('odd ' + E.test(2, [new Sh(1), new Odd(4)], null).dist);
var Alt = function (k) { this.k = k; }
Alt.prototype.isect = function (ray) { return { hit: 1, dist: ray + this.k, col: { r: 1, g: 2 }, tag: 7 }; };
out.push('alt ' + use(3, [new Sh(1), new Alt(2), new Sh(2)]));
/* collections while results are alive */
var junk = [];
for (var r = 0; r < 300; r++) { junk.push(E.test(r % 13, sh, null)); if (junk.length > 20) junk = []; }
out.push('gc ' + junk.length + ' ' + (junk.length ? junk[0].dist : -1));
/* after the storm of unseen classes, back to the training shapes */
var storm = 0;
for (var r = 0; r < 400; r++) storm += use(r % 10, shb);
out.push('storm ' + storm);
out.push('after ' + use(7, sh) + ' ' + use(2, shb));
/* a change of the prototype */
Inf.prototype.extra = 5;
out.push('proto ' + use(8, sh) + ' ' + E.test(8, sh, null).extra);
Sh.prototype.isect = function (ray) { var i = new Inf(); i.hit = 1; i.dist = ray + this.k + 100; return i; };
out.push('swapped ' + use(2, sh));
/* a setter, then a read-only property, where the result's own store goes */
delete Inf.prototype.hits;
Object.defineProperty(Inf.prototype, 'hits', { set: function (v) { out.push('set ' + v); }, get: function () { return 9; }, configurable: true });
out.push('setter ' + use(4, sh));
Object.defineProperty(Inf.prototype, 'hits', { value: 1, writable: false, configurable: true });
out.push('fixed ' + use(4, sh) + ' ' + Object.keys(E.test(4, sh, null)).join());
`);
globalThis.result = out.join("\n");
