var TRAIN = false;
var NL = String.fromCharCode(10);
var AIP = Object.getPrototypeOf([][Symbol.iterator]());
var origNext = AIP.next, origIter = Array.prototype[Symbol.iterator];
function sum3(a, b, c) { return (a + b + c) | 0; }
function restParam(first, ...rest) { return (first + rest.length + (rest.length ? rest[0] : 0)) | 0; }
function setNext(f) { AIP.next = f; }
function setIter(f) { Array.prototype[Symbol.iterator] = f; }
function oneNext() { this.k = (this.k || 0) + 1; return this.k > 1 ? { done: true, value: undefined } : { done: false, value: 9 }; }
function* twoIter() { yield 3; yield 4; }
function kSpread(n, mode) {
  var args = [1, 2, 3], other = [4, 5], i, h = 0, m;
  for (i = 0; i < n; i++) {
    if (mode === 1 && i === (n >> 1)) setNext(oneNext);
    if (mode === 2 && i === (n >> 1)) setIter(twoIter);
    args[0] = i & 15;
    m = [...args, ...other];
    h = (h * 31 + sum3(...args) + restParam(i, ...other) + m.length + (m[1] | 0) + sum3.apply(null, args)) | 0;
  }
  setNext(origNext);
  setIter(origIter);
  return h;
}
var out = ['train ' + kSpread(3000, 0)];
if (!TRAIN) { out.push(kSpread(3000, 0)); out.push(kSpread(3000, 1)); out.push(kSpread(3000, 0)); out.push(kSpread(3000, 2)); out.push(kSpread(3000, 0)); }
print(out.join(NL));
