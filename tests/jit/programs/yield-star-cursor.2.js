var TRAIN = true; 
var NL = String.fromCharCode(10);
var AI = Object.getPrototypeOf([][Symbol.iterator]());
function* overArray(a) { yield* a; }
function* overString(s) { yield* s; }
function* overPair(a) { var r = yield* a; return r; }
function* nestedStar(a) { yield 0; yield* overArray(a); yield* [9, 8]; }
function collect(g) { var r = [], x; for (x of g) r.push(x); return r.join(); }
function run(n) {
  var h = 0, i;
  for (i = 0; i < n; i++) {
    h = (h * 31 + collect(overArray([1, 2, i & 3])).length + collect(overString("ab" + (i & 1))).length + collect(nestedStar([i & 7])).length) | 0;
  }
  return h;
}
var out = ['train ' + run(3000)];
if (!TRAIN) {
  out.push(run(3000));
  out.push(collect(overArray([1, 2, 3])) + ' ' + collect(overString("xyz")) + ' ' + collect(nestedStar([5, 6])));
  var g = overArray([1, 2, 3]); g.next(); out.push(JSON.stringify([g.return(7), g.next()]));
  var logRet = []; AI.return = function () { logRet.push("r"); return {}; };
  g = overArray([1, 2, 3]); g.next(); g.return(1); out.push(logRet.length);
  delete AI.return;
  out.push(collect(overArray(new Set([4, 5]))) + ' ' + collect(overArray(new Map([[1, 2]]).keys())));
  var holey = [1, , 3]; out.push(collect(overArray(holey)));
  var shadow = 0, orig = Array.prototype[Symbol.iterator];
  Array.prototype[Symbol.iterator] = function () { shadow++; return orig.call(["Q"]); };
  out.push(collect(overArray([1, 2])) + ' ' + shadow);
  Array.prototype[Symbol.iterator] = orig;
}
var text = out.join(NL), hsh = 0, i;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
print(text);
