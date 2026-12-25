class Base {
  constructor(x) { this.x = x; this.y = x * 2; }
  get z() { return this.x + 1; }
  inc() { this.y = this.y + this.x; return this; }
}
class Derived extends Base {
  constructor(x) { super(x); this.w = x + 1; }
  inc() { super.inc(); this.w++; return this; }
}
var hook = function (i) { };
function loop(n, off) {
  var i, h = 0, o;
  for (i = 0; i < n; i++) {
    hook(i);
    o = (i & 1) ? new Derived(i + off) : new Base(i + off);
    o.inc().inc();
    h = (h * 31 + o.z + o.y + (o.w | 0)) | 0;
  }
  return h;
}
class SBase { constructor(a) { this.a = a; this.b = a + 1; } sum() { return this.a + this.b; } }
class SDer extends SBase { constructor(a) { super(a); this.x = a * 2; } sum() { return super.sum() + this.x; } }
var sobjs, hook2 = function (i) { };
function loop2(n, off) {
  var i, h = 0;
  sobjs = [new SBase(1 + off), new SDer(2 + off), new SBase(3 + off), new SDer(4 + off)];
  for (i = 0; i < n; i++) { hook2(i); h = (h + sobjs[i & 3].sum()) | 0; }
  return h;
}
var out = [], t = 0, i;
for (i = 0; i < 60; i++) t = (t + loop(3000, 0)) | 0;
for (i = 0; i < 60; i++) t = (t + loop2(3000, 0)) | 0;
out.push('train ' + t);
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
