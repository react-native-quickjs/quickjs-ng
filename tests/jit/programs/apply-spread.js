var TRAIN = false;
function sum3(a, b, c) { return (a + b + c) | 0; }
function cnt() { return arguments.length * 100 + (arguments.length ? arguments[0] : 0); }
function rp(first, ...rest) { return first + ':' + rest.length + ':' + (rest.length ? rest[rest.length - 1] : '-'); }
function rp2(...all) { all.push(1); return all.length + ':' + all[0]; }
function self() { return this === null ? 'null' : typeof this === 'object' ? 'obj' + this.k : String(this); }
function drive(args, other) {
  return sum3.apply(null, args) + ':' + cnt.apply(null, other) + ':' + self.apply({ k: 3 }, args) + ':' + sum3(...args) + ':' + cnt(...other, ...args);
}
var big0 = [1, 2, 3, 4, 5, 6, 7];
var out = [], t = 0, i;
for (i = 0; i < 3000; i++) t = (t + rp(i, 1).length + rp2(i, 2, 3).length + rp.apply(null, [i, 2, 3]).length) | 0;
for (i = 0; i < 3000; i++) t = (t + drive([1, 2, i & 7], [4, 5]).length) | 0;
var obj0 = { k: 1, m: function () { return arguments.length; } };
for (i = 0; i < 3000; i++) t = (t + obj0.m(...[1, 2], i) + sum3(...[1, 2, i & 3]) + obj0.m(i, ...[1, 2], ...[3])) | 0;
out.push('train ' + t);
if (!TRAIN) {
  function show(f) { try { return String(f()); } catch (e) { return 'E:' + e.name + ':' + e.message; } }
  out.push(show(function () { return drive([1, 2, 3], [9]); }));
  out.push(show(function () { return drive([1, 2, 3, 4, 5, 6, 7, 8, 9, 10], [9, 8, 7, 6, 5, 4, 3, 2, 1, 0]); }));
  var holey = [1, , 3]; 
  out.push(show(function () { return drive(holey, [1]); }));
  out.push(show(function () { return drive({ length: 3, 0: 1, 1: 2, 2: 3 }, [1]); }));
  out.push(show(function () { return drive(null, [1]); }));
  out.push(show(function () { return drive([1, 2, 3], undefined); }));
  out.push(show(function () { return sum3.apply(null, [1, 2, 3], 4); }));
  out.push(show(function () { return sum3.apply(null); }));
  var grow = [1, 2, 3];
  function mutate() { grow.length = 0; grow.push(100, 200); return arguments.length + ':' + arguments[0] + ':' + arguments[2]; }
  out.push(show(function () { return mutate.apply(null, grow); }));
  function thrower(a) { if (a === 2) throw new RangeError('two'); return a; }
  out.push(show(function () { return thrower.apply(null, [2]); }));
  out.push(show(function () { return Math.max.apply(null, [1, 5, 3]) + ':' + String.prototype.concat.apply('a', ['b', 'c']); }));
  var origApply = Function.prototype.apply;
  Function.prototype.apply = function (a, b) { return 'patched:' + (b ? b.length : -1); };
  out.push(show(function () { return sum3.apply(null, [1, 2, 3]); }));
  Function.prototype.apply = origApply;
  out.push(show(function () { return drive([1, 2, 3], [5]); }));
  var obj = { k: 7, m: function () { return this.k + ':' + arguments.length + ':' + Array.prototype.join.call(arguments, ','); } };
  function viaSpread(a, b) { return obj.m(...a) + '|' + obj.m(1, ...a, 2, ...b) + '|' + sum3(...a) + '|' + cnt(...a, ...b); }
  out.push(show(function () { return viaSpread([1, 2, 3], [4]); }));
  out.push(show(function () { return viaSpread('abc', new Set([1, 2])); }));
  out.push(show(function () { return viaSpread((function* () { yield 5; yield 6; })(), [7, 8, 9, 10, 11, 12, 13, 14, 15]); }));
  out.push(show(function () { return viaSpread(null, [1]); }));
  out.push(show(function () { return viaSpread({ [Symbol.iterator]: function () { throw new Error('iter'); } }, [1]); }));
  var arrIt = [1, 2, 3]; arrIt[Symbol.iterator] = function () { return [9, 8][Symbol.iterator](); };
  out.push(show(function () { return viaSpread(arrIt, [4]); }));
  var origIter = Array.prototype[Symbol.iterator];
  Array.prototype[Symbol.iterator] = function () { return [42][Symbol.iterator](); };
  out.push(show(function () { return viaSpread([1, 2, 3], [4]); }));
  Array.prototype[Symbol.iterator] = origIter;
  out.push(show(function () { return viaSpread([1, , 3], [4]); }));
  out.push(show(function () { var f = 5; return f(...[1]); }));
  out.push(show(function () { return viaSpread([1, 2, 3, 4, 5, 6, 7, 8, 9], [1, 2, 3, 4, 5, 6, 7, 8, 9]); }));
  for (i = 0; i < 3000; i++) viaSpread([1, 2, 3], [4]);
  out.push(show(function () { return viaSpread([1, 2, 3], [4]); }));
  out.push(show(function () { return rp() + '|' + rp(1) + '|' + rp(1, 2, 3) + '|' + rp.apply(null, [1, 2, 3, 4]) + '|' + rp(...[5, 6, 7]) + '|' + rp.call(null, 9, 8) + '|' + rp2() + '|' + rp2(...[1, 2]); }));
  for (i = 0; i < 3000; i++) rp(i, 1, 2);
  out.push(show(function () { return rp(7) + '|' + rp(7, 8, 9, 10, 11, 12, 13, 14, 15) + '|' + rp2.apply(null, big0) + '|' + [1, 2, 3].map(function (x) { return rp(x, x, x); }).join(); }));
  var big = []; for (i = 0; i < 200; i++) big.push(i);
  out.push(show(function () { return cnt.apply(null, big) + ':' + cnt(...big); }));
}
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
