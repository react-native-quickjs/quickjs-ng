var TRAIN = true; 
var NL = String.fromCharCode(10);
var AI = Object.getPrototypeOf([][Symbol.iterator]());
var origNext = AI.next, origIter = Array.prototype[Symbol.iterator];
function swap(a, b) { var t; [a, b] = [b, a]; return a * 10 + b; }
function pairs(m) { var s = 0, k, v; for ([k, v] of m) s = (s * 31 + k.length + v) | 0; return s; }
function nested(a) { var s = 0, x, y; for (x of a) for (y of a) s = (s * 7 + x * y) | 0; return s; }
function early(a) { var n = 0, x; for (x of a) { if (x === 3) break; n += x; } return n; }
function thrower(a) { var n = 0, x; try { for (x of a) { n += x; if (x === 3) throw new Error("x"); } } catch (e) { return n + 100; } return n; }
function inner(a) { var n = 0, x, p, q; for (x of a) { [p, q] = [x, x + 1]; n += p * q; } return n; }
function* gen(a) { var x; for (x of a) yield x * 2; }
function short(a) { var p, q, r; [p, q, r] = a; return (p === undefined ? 1 : p) + (q === undefined ? 2 : q) + (r === undefined ? 4 : r); }
function run(n) {
  var h = 0, i, m = new Map([["a", 1], ["bb", 2]]), a = [1, 2, 3, 4], g, c;
  for (i = 0; i < n; i++) {
    g = 0; for (c of gen([1, 2, 3])) g += c;
    h = (h * 31 + swap(i & 7, 3) + pairs(m) + nested(a) + early(a) + thrower(a) + inner(a) + g + short([1, 2]) + short([1, 2, 3, 4]) + short([])) | 0;
  }
  return h;
}
var out = ['train ' + run(3000)];
if (!TRAIN) {
  out.push(run(3000));
  var log = [];
  AI.return = function () { log.push("ret"); return {}; };
  out.push(run(300) + ' ' + log.length);
  delete AI.return;
  var mid = "", x;
  for (x of [1, 2, 3, 4]) { if (x === 2) AI.return = function () { mid += "R"; return {}; }; mid += x; if (x === 3) break; }
  delete AI.return; out.push(mid);
  var cl = 0; AI.return = function () { cl++; return {}; };
  out.push(early([1, 2, 3, 4]) + ' ' + cl + ' ' + swap(1, 2) + ' ' + short([5, 6]) + ' ' + cl);
  delete AI.return;
  var shadow = 0;
  var m1 = new Map([["z", 1]]);
  Array.prototype[Symbol.iterator] = function () { shadow++; return origIter.call(["Q", "R"]); };
  out.push(swap(1, 2) + ' ' + short([5, 6]) + ' ' + pairs(m1) + ' ' + shadow);
  Array.prototype[Symbol.iterator] = origIter;
  AI.next = function () { return { done: true }; };
  out.push(short([5, 6]) + ' ' + early([1, 2, 3]));
  AI.next = origNext;
  out.push(run(300));
  var holey = [1, , 3]; out.push(short(holey) + ' ' + inner(holey));
  out.push(short("ab") + ' ' + short(new Set([7, 8])));
}
var text = out.join(NL), hsh = 0, i;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
print(text);
