var TRAIN = true; 
var NL = String.fromCharCode(10);
function* g3(n) { yield n; yield n + 1; yield n + 2; }
var GP = Object.getPrototypeOf(g3.prototype), origNext = GP.next;
function stop() { return { done: true, value: undefined }; }
function setGP(f) { GP.next = f; }
function setOwn(f) { g3.prototype.next = f; }
function kGen(n, mode) {
  var i, h = 0, x;
  for (i = 0; i < n; i++) {
    if (mode === 1 && i === (n >> 1)) setGP(stop);
    if (mode === 2 && i === (n >> 1)) setOwn(stop);
    for (x of g3(i & 7)) h = (h * 3 + x) | 0;
  }
  setGP(origNext);
  delete g3.prototype.next;
  return h;
}
var out = ['train ' + kGen(3000, 0)];
if (!TRAIN) { out.push(kGen(3000, 0)); out.push(kGen(3000, 1)); out.push(kGen(3000, 0)); out.push(kGen(3000, 2)); out.push(kGen(3000, 0)); }
print(out.join(NL));
