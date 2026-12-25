var K1 = 1;
class ShBase {
  constructor(a) { this.a = a; this.b = a + 1; }
  sum() { return this.a + this.b; }
  scale(k) { return this.a * k + this.b; }
}
class ShDerX extends ShBase {
  constructor(a) { super(a); this.x = a * 2; }
  sum() { return super.sum() + this.x; }
}
class ShDerY extends ShBase {
  constructor(a) { super(a); this.y = 3; this.z = a; }
  sum() { return this.y + this.z + this.a; }
}
class ShDerXY extends ShDerX {
  constructor(a) { super(a); this.y = 1; }
  scale(k) { return super.scale(k) + this.y + this.x; }
}
function k_class_this_fields(n) {
  var objs = [new ShBase(K1), new ShDerX(2), new ShDerY(3), new ShDerXY(4), new ShBase(5), new ShDerX(6)];
  var i, h = 0, o;
  for (i = 0; i < n; i++) {
    o = objs[i % 6];
    h = (h + o.sum() + o.scale(i & 7)) | 0;
  }
  return h;
}
var r = [k_class_this_fields(30000), k_class_this_fields(30000), k_class_this_fields(7)];
var text = r.map(String).join(','), hsh = 0, j;
for (j = 0; j < text.length; j++) hsh = (hsh * 31 + text.charCodeAt(j)) | 0;
globalThis.result = hsh;
print(text);
