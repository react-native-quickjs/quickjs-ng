var TRAIN = true; 
var SYM = Symbol.for("tag");
function P(a, b) { this.a = a; this.b = b; }
function ty(x) { return typeof x === "object" ? 1 : typeof x === "function" ? 2 : typeof x === "string" ? 3 : typeof x === "number" ? 4 : typeof x === "undefined" ? 5 : typeof x === "boolean" ? 6 : typeof x === "symbol" ? 7 : typeof x === "bigint" ? 8 : 9; }
function tn(x) { var t = typeof x; return t + t.length; }
function sym(o) { return (o !== null && typeof o === "object" && o.t === SYM) ? 1 : 0; }
function se(a, b) { return (a === b ? 1 : 0) + (a !== b ? 2 : 0) + (a == b ? 4 : 0); }
function two(o) { var s = o.a, t = o.b; o.a = s + 1; o.b = t + 1; return s + t + o.a + o.b; }
function chg(o) { delete o.b; o.b = 5; }
function mid(o) { var a = o.a; chg(o); return a + ":" + o.b + ":" + o.a; }
function del(o) { var a = o.a; delete o.a; var b = o.b; o.a = 7; return a + ":" + b + ":" + o.a; }
function loop(n, vals) {
  var h = 0, k, v, objs = [];
  for (k = 0; k < 4; k++) objs.push(new P(k, k + 1));
  for (k = 0; k < n; k++) {
    v = vals[k % vals.length];
    h = (h + ty(v) * 3 + tn(v).length + sym(v) + se(v, vals[(k + 1) % vals.length])) | 0;
    h = (h + two(objs[k & 3])) | 0;
  }
  return h;
}
var base = [{ t: SYM }, { t: 1 }, 1, 2.5, "s", "str", new P(1, 2), function () {}, [1, 2]];
var late = new P(1, 2); late.c = 3;
function readc(o) { return o.c; }
var out = [], t = 0, i;
try { for (i = 0; i < 300; i++) t = (t + loop(60, base) + readc(late)) | 0; } catch (e) { out.push("EXC train " + e); }
out.push("train " + t);
if (!TRAIN) try {
  function tr(f) { try { return String(f()); } catch (e) { return e.constructor.name; } }
  var odd = [null, undefined, true, false, Symbol("x"), SYM, 10n, class K {}, () => 1, new Date(0), new Proxy(function () {}, {}), new Proxy({}, {}), Object(SYM), Object(1n), NaN, -0, "", new String("a"), Symbol.iterator];
  for (i = 0; i < odd.length; i++) out.push(tr(() => ty(odd[i]) + "/" + tn(odd[i]) + "/" + sym(odd[i])));
  for (i = 0; i < odd.length; i++) out.push(tr(() => se(odd[i], odd[(i + 1) % odd.length]) + "," + se(odd[i], odd[i]) + "," + se(SYM, odd[i]) + "," + se(odd[i], SYM)));
  out.push(tr(() => sym({ t: Symbol.for("tag") }) + "" + sym({ t: Symbol("tag") }) + sym({ t: "tag" }) + sym({ get t() { return SYM; } }) + sym(new Proxy({}, { get: () => SYM }))));
  out.push(tr(() => loop(40, odd.filter((x) => typeof x !== "symbol" || x === SYM))));
  var o1 = new P(1, 2), o2 = new P(3, 4); o2.c = 9; var o3 = new P(5, 6); delete o3.a; o3.a = 8; var o4 = { b: 1, a: 2 };
  var o5 = new P(1, 2); Object.defineProperty(o5, "a", { get() { return 40; }, set(v) { out.push("set " + v); } });
  var o6 = new P(1, 2); Object.freeze(o6);
  out.push(tr(() => two(o1)) + tr(() => two(o2)) + tr(() => two(o3)) + tr(() => two(o4)) + tr(() => two(o5)) + tr(() => two(o6)) + tr(() => two({ a: "x", b: "y" })));
  out.push(tr(() => mid(new P(1, 2))) + " " + tr(() => mid(o2)) + " " + tr(() => del(new P(1, 2))) + " " + tr(() => del(o3)) + " " + tr(() => del(o4)));
  var pr = new P(1, 2); Object.setPrototypeOf(pr, new P(0, 0));
  out.push(tr(() => two(pr)) + tr(() => mid(pr)));
  for (i = 0; i < 400; i++) mid(new P(i, i));
  out.push(tr(() => mid(new P(1, 2))) + tr(() => del(new P(3, 4))));
} catch (e) { out.push("EXC " + e); }
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
