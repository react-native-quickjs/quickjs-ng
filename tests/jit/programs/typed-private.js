class PvVec {
  #x; #y; #z;
  constructor(x, y, z) { this.#x = x; this.#y = y; this.#z = z; }
  get x() { return this.#x; } get y() { return this.#y; } get z() { return this.#z; }
  dot(o) { return this.#x * o.#x + this.#y * o.#y + this.#z * o.#z; }
  add(o) { return new PvVec(this.#x + o.#x, this.#y + o.#y, this.#z + o.#z); }
  scale(k) { return new PvVec(this.#x * k, this.#y * k, this.#z * k); }
}
class PvRay { constructor(o, d) { this.o = o; this.d = d; } at(t) { return this.o.add(this.d.scale(t)); } }
function k_private_vec(n) {
  var r = new PvRay(new PvVec(0, 0, 0), new PvVec(1, 0.5, 0.25)), i, h = 0, p;
  for (i = 0; i < n; i++) {
    p = r.at(i & 15);
    h = (h + (p.dot(r.d) * 8 | 0) + p.x + p.y) | 0;
  }
  return h;
}
var r = [k_private_vec(30000), k_private_vec(30000), k_private_vec(7)];
var text = r.map(String).join(','), hsh = 0, j;
for (j = 0; j < text.length; j++) hsh = (hsh * 31 + text.charCodeAt(j)) | 0;
globalThis.result = hsh;
print(text);
