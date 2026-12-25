// Strings of many pieces made at once: every type of piece, pieces with side effects, wide ones, long ones, more pieces than one call takes; += of strings.
function check(got, want, what) { if (got !== want) throw Error(what + ": " + got + " instead of " + want); }
function tag(n, i, s, d) { return `<${n} id=${i} state=${s} depth=${d}>`; }
function plus(n, i, s, d) { return "<" + n + " id=" + i + " state=" + s + " depth=" + d + ">"; }
function twenty(a, b, c) { return a + "1" + b + "2" + c + "3" + a + "4" + b + "5" + c + "6" + a + "7" + b + "8" + c + "9" + a + "x"; }
var log = ""; var obj = { toString() { log += "o"; return "OBJ"; } }, sym = Symbol("s");
var vals = ["View", 7, null, undefined, true, 1.5, -0, NaN, "\u0394", "x".repeat(300), "", 1e21, 123456789];
for (var i = 0; i < 9000; i++) {
  var a = vals[i % 13], b = vals[(i * 5) % 13], c = vals[(i * 7) % 13];
  if (i < 3000) a = "View", b = i, c = "on";
  var w = "<" + String(a); w = w + " id="; w = w + String(b); w = w + " state="; w = w + String(c); w = w + " depth="; w = w + String(i); w = w + ">";
  if (tag(a, b, c, i) !== w) throw Error("template " + i); if (plus(a, b, c, i) !== w) throw Error("plus " + i);
  var A = String(a), B = String(b), C = String(c); if (twenty(A, b, c) !== [A, "1", B, "2", C, "3", A, "4", B, "5", C, "6", A, "7", B, "8", C, "9", A, "x"].join("")) throw Error("twenty " + i);
}
for (var i = 0; i < 500; i++) check(tag(obj, i, obj, 1), "<OBJ id=" + i + " state=OBJ depth=1>", "objects"); check(log.length, 1000, "how often"); var e = ""; try { tag(1, 2, sym, 3); } catch (x) { e = x.name; } check(e, "TypeError", "a symbol");
function build(p, n) { var s = ""; for (var i = 0; i < n; i++) s += p[i]; return s; } var pieces = []; for (var i = 0; i < 200; i++) pieces.push("item" + i + ",");
var want = pieces.join(""); for (var i = 0; i < 1500; i++) if (build(pieces, 200) !== want) throw Error("built"); check(build([1, 2, "a", 3, null], 5), "12a3null", "mixed"); check(build([obj, obj], 2), "OBJOBJ", "objects added"); check(build([1n, "n"], 2), "1n", "a bigint");
function add(a, b) { return a + b; } for (var i = 0; i < 3000; i++) check(add("a" + i, "b"), "a" + i + "b", "add"); check(add(1, "b"), "1b", "a number first"); check(add(1, 2), 3, "numbers"); check(add(1n, 2n), 3n, "bigints"); check(add([1], 2), "12", "an array"); check(add(undefined, 1) !== add(undefined, 1), true, "NaN");
for (var i = 0; i < 400; i++) { check(Math.max(), -Infinity, "max of none"); check(Math.min(), Infinity, "min of none"); check("abcABC09".split("").join("-"), "a-b-c-A-B-C-0-9", "split"); check("a\u0394b\xe9".split("").length, 4, "split wide"); check("abc".split("", 2).join(), "a,b", "split limited"); }
var q = "hello".split(""); q.push("!"); q[0] = "j"; check(q.join(""), "jello!", "the array is an ordinary one"); check("\x00\xff\x80".split("").map(c => c.charCodeAt(0)).join(), "0,255,128", "all narrow characters");
print("joins-long: ok");
