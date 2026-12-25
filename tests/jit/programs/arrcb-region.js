function k(a, lim0) {
  var h = 0, t, limit = lim0;
  var e = a.every(function (x) { return x >= limit; });
  var s = a.some(function (x) { return x === limit * 3 + 1000; });
  t = a.reduce(function (acc, x) { return (acc + x + limit) | 0; }, 0);
  a.forEach(function (x) { h = (h + (x & limit)) | 0; });
  var r1 = a.length ? a.reduce(function (acc, x) { return acc > x ? acc : x; }) : -1;
  return [e, s, t, h, r1].join(',');
}
function kh(a, init) { var h = init, m = 2; a.forEach(function (x) { h = (h + (x & m)) | 0; }); return String(h); }
function kv(a) { var lim = 5, n = 0; return [a.every(function (x) { return x > lim; }), a.some(function (x) { return x > lim + n; })].join(); }
var TRAIN = false;
var out = [], tot = 0, i;
var base = []; for (i = 0; i < 40; i++) base.push(i * 3 + 1);
for (i = 0; i < 3000; i++) tot = (tot + k(base, i & 15).length) | 0;
for (i = 0; i < 3000; i++) tot = (tot + kh(base, i & 7).length) | 0;
out.push('train ' + tot);
if (!TRAIN) {
  out.push(k(base, 3));
  out.push(k([1.5, 2.5, 3.5], 1));
  out.push(k(['1', '2', '3'], 1));
  out.push(k([{ valueOf() { return 7; } }, 2, 3], 1));
  var hole = [1, , 3, 4]; out.push(k(hole, 1));
  var sh = [1, 2, 3, 4]; sh.length = 2; out.push(k(sh, 1));
  class MyArr extends Array {} ; out.push(k(MyArr.from([4, 5, 6]), 2));
  out.push(k(new Int32Array([5, 6, 7]), 2));
  out.push(k({ length: 3, 0: 1, 1: 2, 2: 3, every: Array.prototype.every, some: Array.prototype.some, reduce: Array.prototype.reduce, forEach: Array.prototype.forEach }, 1));
  var big = []; for (i = 0; i < 200000; i++) big.push(i & 31);
  out.push(k(big, 2));
  var thrown = ''; try { [].reduce(function (a, b) { return a + b; }); } catch (e) { thrown = e.name; } out.push('empty reduce ' + thrown);
  out.push(k([], 1));
  out.push(k([7], 1));
  var big2 = []; big2[3] = 1; big2.length = 6; out.push(k(big2, 0));
  out.push(kv([6, 7, 8]) + ' ' + kv(['9', 1]));
  /* a captured variable the loop writes lives in a local while it runs: the engine takes over at the element after earlier stores, from the frame's slot */
  out.push(kh([1, 2, 3, '4', 5], 0));
  out.push(kh([1, 2, 3, 1.5, 5], 0));
  out.push(kh([1, 2, { valueOf() { out.push('valueOf'); return 3; } }, 5], 0));
  out.push(kh(base, '5'));
  out.push(kh(base, 2.5));
  out.push(kh(base, { valueOf() { return 9; } }));
  out.push(kh([], 4));
  out.push(kh([3], 2147483647));
  out.push(k([1, 2, 3, '4', 5], 1));
  var save = Array.prototype.every;
  Array.prototype.every = function () { return 'patched'; };
  out.push(k(base, 3));
  Array.prototype.every = save;
  out.push(k(base, 3));
}
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
