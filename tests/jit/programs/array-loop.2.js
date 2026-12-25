function show(v) { return JSON.stringify(v); }
function run(a, hook, thisArg) {
  var log = [];
  var m = a.map(function (x, i, arr) { if (hook) hook(arr, i); log.push(i); return typeof x === 'number' ? x * 2 : String(x); });
  var f = a.filter(function (x, i, arr) { if (hook) hook(arr, i); return (i & 1) === 0; });
  var e = a.every(function (x, i, arr) { if (hook) hook(arr, i); return x !== 99; });
  var s = a.some(function (x, i, arr) { if (hook) hook(arr, i); return x === 3; });
  var sum = 0;
  a.forEach(function (x, i) { if (hook) hook(a, i); sum += typeof x === 'number' ? x : 0; if (this && this.t) sum += this.t; }, thisArg);
  var r = a.reduce(function (acc, x, i, arr) { if (hook) hook(arr, i); return acc + (typeof x === 'number' ? x : 0) + i; }, 0);
  var rr = a.reduceRight(function (acc, x, i) { return acc + String(x) + i; }, '');
  var r0;
  try { r0 = a.reduce(function (p, c) { return p + c; }); } catch (e) { r0 = e.name; }
  return show(m) + ' ' + show(f) + ' ' + e + ' ' + s + ' ' + sum + ' ' + show(log) + ' ' + r + ' ' + rr + ' ' + r0;
}
var TRAIN = true; 
var out = [], t = 0, i;
for (i = 0; i < 2000; i++) t = (t + run([i, i + 1, 3, 4]).length) | 0;
out.push('train ' + t);
if (!TRAIN) {
  out.push(run([1, 2, 3, 4, 5]));
  out.push(run([]));
  out.push(run([1, 2, 3], function (arr, i) { if (i === 0 && arr.length < 6) arr.push(7); }));
  out.push(run([1, 2, 3, 4], function (arr, i) { if (i === 1) arr.length = 2; }));
  out.push(run([1, , 3, 4]));
  out.push(run([1, 2, 3], function (arr, i) { if (i === 0) Object.defineProperty(arr, 2, { get() { return 99; }, configurable: true }); }));
  out.push(run([1.5, 2.5, 3.5]));
  var big = []; big[5] = 1; big.length = 8;
  out.push(run(big));
  out.push(run([1, 2, 3], null, { t: 10 }));
  var like = { length: 3, 0: 'a', 1: 'b', 2: 'c' };
  out.push(show(Array.prototype.map.call(like, function (x) { return x + x; })));
  class MyArray extends Array {}
  var ma = MyArray.from([1, 2, 3]);
  out.push(run(ma) + ' ' + (ma.map(function (x) { return x; }) instanceof MyArray));
  var thrown = '';
  try { [1, 2, 3].map(function (x) { if (x === 2) throw new Error('boom ' + x); return x; }); } catch (e) { thrown = e.message; }
  out.push('thrown ' + thrown);
  var long = [];
  for (i = 0; i < 5000; i++) long.push(i);
  out.push(run(long).length);
  var objs = [];
  for (i = 0; i < 300; i++) objs.push({ i: i });
  var copies = objs.map(function (o) { return { i: o.i, k: o.i * 2 }; });
  out.push(copies.length + ' ' + copies[299].k + ' ' + copies.filter(function (o) { return o.i % 3 === 0; }).length);
}
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
