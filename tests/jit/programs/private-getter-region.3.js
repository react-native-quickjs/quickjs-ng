class PVec {
  #x; #y;
  constructor(x, y) { this.#x = x; this.#y = y; }
  get x() { return this.#x; }
  get y() { return this.#y; }
  dot(o) { return this.#x * o.#x + this.#y * o.#y; }
  add(o) { return new PVec(this.#x + o.#x, this.#y + o.#y); }
}
class POther {
  #x; #y;
  constructor(x, y) { this.#x = x; this.#y = y; }
  get x() { return this.#x; }
  get y() { return this.#y; }
}
var hook = function (i) { };
var mkB = function () { return new PVec(3, 4); };
function loop(n) {
  var a = new PVec(1, 2), b = mkB(), h = 0, i, p;
  for (i = 0; i < n; i++) {
    hook(i);
    p = a.add(b);
    h = (h + p.dot(b) + p.x + p.y) | 0;
  }
  return h;
}
var out = [], t = 0, i;
for (i = 0; i < 60; i++) t = (t + loop(3000)) | 0;
out.push('train ' + t);
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
