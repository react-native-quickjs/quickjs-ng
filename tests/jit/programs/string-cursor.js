var TRAIN = false;
var NL = String.fromCharCode(10);
var SI = Object.getPrototypeOf(""[Symbol.iterator]());
var origNext = SI.next, origIter = String.prototype[Symbol.iterator];
function sumChars(s) {
  var h = 0, c;
  for (c of s) h = (h * 31 + c.length + c.charCodeAt(0)) | 0;
  return h;
}
function firstTwo(s) { var a, b; [a, b] = s; return (a === undefined ? 1 : a.length) * 3 + (b === undefined ? 1 : b.length); }
function early(s) { var n = 0, c; for (c of s) { if (n++ === 2) break; } return n; }
function thrower(s) { var n = 0, c; try { for (c of s) { n++; if (n === 3) throw new Error("x"); } } catch (e) { return n + 100; } return n; }
function* yielder(s) { var c; for (c of s) yield c; }
function run(n, strs) {
  var h = 0, i, s;
  for (i = 0; i < n; i++) {
    s = strs[i % strs.length];
    h = (h * 31 + sumChars(s) + firstTwo(s) + early(s) + thrower(s)) | 0;
  }
  return h;
}
var P = String.fromCharCode(0xd83d, 0xde00);
var strs = ["abcdef", "", "x", "a" + P + "b", String.fromCharCode(0xd800) + "z", String.fromCharCode(0xe9, 0x4e2d, 0x6587), "lone" + String.fromCharCode(0xdc00)];
var out = ['train ' + run(6000, strs)];
if (!TRAIN) {
  out.push(run(6000, strs));
  var g = [], c; for (c of yielder("a" + P + "z")) g.push(c.length); out.push(g.join());
  var log = [];
  SI.return = function () { log.push("ret"); return {}; };
  out.push(run(900, strs) + ' ' + log.length);
  delete SI.return;
  var shadow = 0;
  String.prototype[Symbol.iterator] = function () { shadow++; return ["Q", "R"][Symbol.iterator](); };
  out.push(sumChars("abc") + ' ' + shadow);
  String.prototype[Symbol.iterator] = origIter;
  SI.next = function () { return { done: true }; };
  out.push(sumChars("abc"));
  SI.next = origNext;
  out.push(run(900, strs));
  var Obj = new String("ab"); out.push(sumChars(Obj));
  var mid = ""; for (c of "abcd") { if (c === "b") SI.return = function () { mid += "R"; return {}; }; mid += c; if (c === "c") break; }
  delete SI.return; out.push(mid);
}
var text = out.join(NL), hsh = 0, i;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
print(text);
