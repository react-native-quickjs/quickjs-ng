function Other() {}
var other = new Other();
function P() { this.pos = 0; this.k = 0; }
P.prototype.tick = function () {
  for (var i = 0; i < 2; i++) this.pos = this.pos + 1;
  if ((this.pos & 127) == 0) { this.k = this.k + 1; Other.prototype["w" + (this.k & 7)] = this.k; }
  return { at: this.pos };
};
P.prototype.next = function (c) { return c.override(this); };
function Ctx(f) { this.override = f; }
function drive(p, c, n) {
  var s = 0;
  for (var i = 0; i < n; i++) s = (s + p.next(c).at) | 0;
  return s;
}
var p = new P(), c = new Ctx(function (q) { return q.tick(); });
var t = 0;
for (var k = 0; k < 300; k++) t = (t + drive(p, c, 1000)) | 0;
print(t);
print(p.pos);
