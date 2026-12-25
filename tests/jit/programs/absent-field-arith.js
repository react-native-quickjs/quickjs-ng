var TRAIN = false;
function A(v) { this.pad = 1; this.v = v; this.n = null; }
A.prototype.get = function () { return this.v + this.pad; };
A.prototype.mul = function () { return this.v * this.pad - this.pad / this.v + this.v % this.pad; };
function B(v) { this.q = 0; this.v = v; }
B.prototype = Object.create(A.prototype);
function C(v) { this.v = v; this.pad = 2; }
C.prototype = Object.create(A.prototype);
function D(v) { this.pad = "s"; this.v = v; }
D.prototype = Object.create(A.prototype);
function E() { this.pad = 5; }
E.prototype = Object.create(A.prototype);
function run(n, os) {
  var h = 0, i, r;
  for (i = 0; i < n; i++) { r = os[i % os.length].get() + os[i % os.length].mul(); h = (h + (r !== r ? 7 : typeof r === "string" ? r.length : r)) | 0; }
  return h;
}
var out = [], base = [new A(1), new B(2), new C(3), new A(4)];
out.push('train ' + run(6000, base));
if (!TRAIN) {
  out.push(run(6000, base));
  out.push(run(900, [new A(1), new D(2), new E(), new B(3), new C(4)]));
  A.prototype.pad = 10;
  out.push(run(900, base));
}
var text = out.join('\n'), hsh = 0, i;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
