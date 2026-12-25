// `new` of functions written in C: what they make, errors with their stack, a changed prototype, subclasses, arguments left out.
function check(got, want, what) { if (got !== want) throw Error(what + ": " + got + " instead of " + want); }
function mapOf(n) { var m = new Map; for (var i = 0; i < n; i++) m.set(i, i); return m.size; }
function errOf(t) { return new Error(t); }
function ta(n) { return new Uint8Array(n); }
function date(t) { return new Date(t).getTime(); }
function setOf(a) { return new Set(a).size; }
function bad() { return new Uint8Array(-1); }
function weak() { return new WeakMap instanceof WeakMap; }
function noNew() { return new Symbol; }
for (var i = 0; i < 6000; i++) {
  check(mapOf(3), 3, "Map"); check(errOf("m" + i).message, "m" + i, "Error"); check(ta(i & 7).length, i & 7, "Uint8Array");
  check(date(i), i, "Date"); check(setOf([1, 1, 2]), 2, "Set"); check(weak(), true, "WeakMap");
  if ((i & 63) === 0) { var n = ""; try { bad(); } catch (e) { n = e.name; } check(n, "RangeError", "bad length"); n = ""; try { noNew(); } catch (e) { n = e.name; } check(n, "TypeError", "Symbol"); }
}
check(/errOf/.test(errOf("s").stack), true, "the stack names the caller");
class M2 extends Map { constructor(a) { super(a); this.t = 1; } } function sub() { return new M2([[1, 2]]); }
for (var i = 0; i < 3000; i++) { var s = sub(); check(s.get(1) + s.t, 3, "subclass"); check(s instanceof M2, true, "its prototype"); }
function thrown(it) { try { return new Set(it); } catch (e) { return e; } }
var it = { [Symbol.iterator]() { throw 5; } }; for (var i = 0; i < 2000; i++) check(thrown(it), 5, "thrown in the iterator");
print("native-new: ok");
