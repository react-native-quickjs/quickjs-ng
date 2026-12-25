var TRAIN = false;
var NL = String.fromCharCode(10);
function* objDefault(a, { c } = { c: 7 }) { yield a + c; }
function* arrObjDefault([a, b], { c } = { c: 7 }) { yield a + b + c; }
function* twoDefaults(a, { c } = { c: 1 }, [d] = [2]) { yield a * 100 + c * 10 + d; }
function* usedAfter(a, { c, e = 5 } = {}) { var s = a + c; yield s; yield s + e; }
function* liveTemp(a, b) { var r = a * 3 + b * 5 + (yield a) + a + b; yield r; return r; }
function* liveTwoYields(a) { var t = a + 1, u = a * 2; var x = t + (yield t) + u; var y = x + (yield u) + t; yield y; }
function run(n) {
  var h = 0, i, it, x;
  for (i = 0; i < n; i++) {
    for (x of objDefault(i & 3)) h = (h * 31 + x) | 0;
    for (x of arrObjDefault([i & 3, 2])) h = (h * 31 + x) | 0;
    for (x of twoDefaults(i & 3)) h = (h * 31 + x) | 0;
    for (x of usedAfter(i & 3, { c: 2 })) h = (h * 31 + x) | 0;
    it = liveTemp(i & 3, 2); h = (h * 31 + it.next().value + it.next(i & 7).value) | 0;
    it = liveTwoYields(i & 3); h = (h * 31 + it.next().value + it.next(i & 5).value + it.next(3).value) | 0;
  }
  return h;
}
var out = ['train ' + run(3000)];
if (!TRAIN) {
  out.push(run(3000));
  var g = objDefault(1, { c: 4 }); out.push(JSON.stringify([g.next(), g.next()]));
  g = twoDefaults(1, undefined, undefined); out.push(JSON.stringify([g.next(), g.next()]));
  g = liveTemp(1, 2); out.push(JSON.stringify([g.next(), g.next(10), g.next()]));
}
var text = out.join(NL), hsh = 0, i;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
print(text);
