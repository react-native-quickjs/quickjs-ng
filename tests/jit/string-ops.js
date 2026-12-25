// for-of, spread, slice, substring, substr, startsWith, endsWith, includes and indexOf of strings, with every kind of argument.
var log = typeof console !== "undefined" ? console.log : print;
var h = 0;
function add(x) { x = typeof x + ":" + String(x); for (var i = 0; i < x.length; i++) h = (Math.imul(h, 31) + x.charCodeAt(i)) | 0; return x; }
var S = ["", "a", "ab", "abcab", "0123456789abcdef", "\u0142\u00f3d\u017a", "x\ud83d\udca9y", "\ud83d", "\udca9\ud83d", "\uff0c\uffff", "a\u00e9\u00ffb", "l".repeat(40) + "ab", "\u4e2d".repeat(30) + "ab"];
function each(s) { var r = "", n = 0; for (var c of s) { r += "<" + c + ">"; n++; } return r + n; }
function count(s) { var n = 0; for (var c of s) n++; return n; }
function find(s, x) { var n = 0; for (var c of s) { if (c === x) break; n++; } return n; }
function inner(s) { var n = 0; for (var a of s) for (var b of s) { if (b === "b") continue; if (a === b) n++; } return n; }
function grow(s) { var r = [], t = s; for (var c of t) { t = "zz"; r.push(c); } return r.join("|") + t; }
function spread(s) { return [1, ...s, 2, ...s].join(); }
function from(s) { var [a, b, ...c] = s; return a + "," + b + "," + c.length; }
function cut(s, a, b) { return s.slice(a, b) + "/" + s.substring(a, b) + "/" + s.substr(a, b) + "/" + s.slice(a) + "/" + s.substring(a) + "/" + s.substr(a); }
function has(s, t) { return [s.startsWith(t), s.endsWith(t), s.includes(t), s.indexOf(t), s.lastIndexOf(t)].join(); }
var at = [0, 1, 2, 3, -1, -2, 7, 100, -100, 2147483647, -2147483648, undefined], T = ["", "a", "ab", "b", "cab", "0123456789abcdef", "f", "89abcdef", "abcdef", "\u017a", "\udca9", "y", "ab".repeat(20), "\u4e2dab", "l".repeat(17) + "ab"];
for (var q = 0; q < 60; q++) {
    for (var s of S) {
        add(each(s)); add(count(s)); add(find(s, "b")); add(inner(s)); add(grow(s)); add(spread(s)); add(from(s));
        for (var t of T) add(has(s, t));
        if (q % 8 === 0) for (var a of at) for (var b of at) add(cut(s, a, b));
    }
    if (q === 30) log(h);
}
// what is no primitive string, or no number
function each2(s) { var r = ""; for (var c of s) r += c + ";"; return r; }
for (var q = 0; q < 200; q++) { add(each2("abc")); if (q > 100) { add(each2(new String("xyz"))); add(each2(["p", "q"])); add(each2(new Set("mn"))); } }
for (var q = 0; q < 40; q++) for (var a of [1.5, "2", null, true, NaN, { valueOf() { return 1; } }, -0]) { add(cut("abcdef", a, 3)); add(cut("abcdef", 1, a)); add(has("a null 1.5 true", a)); }
try { has("a", /a/); } catch (e) { add(e.name); }
for (var q = 0; q < 200; q++) { var o = ""; try { for (var c of "abc") { if (c === "b" && q % 3 === 0) throw c; o += c; } } catch (e) { o += "!" + e; } finally { o += "."; } add(o); }
function* gen(s) { for (var c of s) yield c + c; }
for (var q = 0; q < 100; q++) add([...gen("ab\ud83d\udca9")].join());
var rope = ""; for (var i = 0; i < 3000; i++) rope += "ab"; add(count(rope + "c")); add([...(rope + "d")].length);
log(h);
// changed iteration is seen by code that is there already
var proto = Object.getPrototypeOf(""[Symbol.iterator]()), next = proto.next, old = String.prototype[Symbol.iterator];
proto.next = function () { var r = next.call(this); if (!r.done) r.value += "'"; return r; };
log(each("ab"), spread("ab"), from("abc"));
proto.next = next; log(each("ab"), spread("ab"));
proto.return = function () { log("return"); return {}; };
log(find("abc", "b")); delete proto.return;
String.prototype[Symbol.iterator] = function () { return [1, 2][Symbol.iterator](); };
log(each("ab"), spread("ab")); String.prototype[Symbol.iterator] = old; log(each("ab"), h);
