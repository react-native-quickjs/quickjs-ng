function Vec(x, y) { this.x = x; this.y = y; }
function Named(x, y) { this.name = 'n'; this.y = y; this.x = x; }
/* the receivers have two shapes, so the class of a store's receiver is not known */
function make(i) { return i & 1 ? new Vec(1 / 3, -1 / 6) : new Named(-1 / 6, 1 / 3); }
function scale(vs, n) {
  for (var s = 0; s < n; s++)
    for (var i = 0; i < vs.length; i++) { var v = vs[i], k = (s & 3) < 2 ? 2 : 0.5; v.x = v.x * k; v.y = v.y * k; }
  var t = 0; for (var j = 0; j < vs.length; j++) t += vs[j].x - 3 * vs[j].y; return t;
}
var out = [], vs = [];
for (var i = 0; i < 20; i++) vs.push(make(i));
for (var w = 1; w < 9; w++) out.push(scale(vs, 40 * w + 1), scale(vs, 2));
globalThis.result = out.join('\n');
