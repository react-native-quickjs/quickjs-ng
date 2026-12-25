var TRAIN = false;
var keep = [], map = new Map(), gl = null;
function build(i, v) {
  var k = i & 7, o = {};
  o.a = i;
  if (k & 1) o.b = v;
  if (k & 2) o.c = "s" + i;
  if (k & 4) o.d = { inner: i };
  o.e = k;
  o.a = o.a + 1;
  if (k === 3) o.b = o.c;
  if (k === 5) o.d = [i, v];
  return o;
}
function sum(o) { return o.a + "/" + o.b + "/" + o.c + "/" + (o.d && (o.d.inner !== undefined ? o.d.inner : o.d.join("+"))) + "/" + o.e; }
function run(n, tag) {
  var h = "", i, o;
  for (i = 0; i < n; i++) {
    o = build(i, tag);
    if ((i & 255) === 7) keep.push(o);
    if ((i & 511) === 9) map.set(i, o);
    if ((i & 1023) === 11) gl = o;
    h = sum(o);
  }
  return h;
}
function wide(n) {
  var h = 0, i, o, j;
  for (i = 0; i < n; i++) {
    o = {};
    o.f0 = i; o.f1 = 1; o.f2 = 2; o.f3 = 3; o.f4 = 4; o.f5 = 5; o.f6 = 6; o.f7 = 7; o.f8 = 8; o.f9 = 9;
    o.f10 = 10; o.f11 = 11; o.f12 = 12; o.f13 = 13; o.f14 = 14; o.f15 = 15; o.f16 = 16; o.f17 = { x: i };
    o.f0 = o.f17.x + o.f16;
    h = (h + o.f0 + o.f15) | 0;
    if ((i & 1023) === 1) keep.push(o);
  }
  return h;
}
function frozen(n, src) {
  var h = "", i, o;
  for (i = 0; i < n; i++) {
    o = src(i);
    try { o.a = i + 100; o.z = 1; } catch (e) { h += "E"; }
    h = h.slice(-20) + o.a + "," + o.z + ";";
  }
  return h;
}
var N = TRAIN ? 30000 : 3000, out = [];
out.push(run(N, "t"));
out.push(wide(N));
out.push(frozen(TRAIN ? 3000 : 4, function (i) { var o = {}; o.a = i; return o; }));
if (!TRAIN) {
  out.push(frozen(4, function (i) { var o = {}; o.a = i; return Object.freeze(o); }));
  out.push(frozen(4, function (i) { var o = {}; Object.defineProperty(o, "a", { value: i, writable: false }); return o; }));
  out.push(frozen(4, function (i) { var o = {}; o.a = i; Object.preventExtensions(o); return o; }));
  out.push(frozen(4, function (i) { var o = {}; var v = i; Object.defineProperty(o, "a", { get: function () { return v; }, set: function (x) { v = x * 2; } }); return o; }));
  var log = [];
  Object.defineProperty(Object.prototype, "c", { set: function (x) { log.push("set c " + x); }, get: function () { return "protoC"; }, configurable: true });
  out.push(run(16, "p"), log.length + ":" + log.slice(0, 2).join(","));
  delete Object.prototype.c;
  Object.prototype.b = "inheritedB";
  out.push(run(16, "q"));
  delete Object.prototype.b;
  out.push(run(16, "r"));
}
var s = 0, j;
for (j = 0; j < keep.length; j++) s += String(sum(keep[j])).length + (keep[j].f17 ? keep[j].f0 : 0);
out.push(keep.length, s, map.size, sum(map.get(9)), gl && sum(gl));
(typeof print === "function" ? print : console.log)(out.join("\n"));
