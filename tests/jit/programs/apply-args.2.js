var TRAIN = true; 
function target(a, b) { return (a * 3 + b + (this === null || this === undefined ? 0 : (typeof this === 'object' ? this.k : 1))) | 0; }
function count() { return arguments.length * 1000 + (arguments.length ? arguments[arguments.length - 1] | 0 : 0); }
function fwdApply() { return target.apply(this, arguments); }
function fwdCount() { return count.apply(this, arguments); }
function fwdDyn() { return fwdTarget.apply(this, arguments); }
var fwdTarget = target;
function fwdThis() { return self.apply(this, arguments); }
function self() { return this === undefined ? 'u' : this === null ? 'n' : typeof this; }
function allocate(a) { var o = [], i; for (i = 0; i < 50; i++) o.push({ v: a + i }); return o.length + o[49].v; }
function fwdAlloc() { return allocate.apply(this, arguments); }
var obj = { k: 5, fwdApply: fwdApply, fwdCount: fwdCount };
var t = 0, i, out = [];
for (i = 0; i < 4000; i++) t = (t + obj.fwdApply(i, 2) + obj.fwdCount(i, 2) + fwdDyn.call(obj, i, 1) + fwdThis.call(obj) + fwdAlloc(i)) | 0;
out.push('train ' + t);
if (!TRAIN) {
  function show(f) { try { return String(f()); } catch (e) { return 'E:' + e.name + ':' + e.message; } }
  out.push(show(function () { return obj.fwdApply(1, 2); }));
  out.push(show(function () { return obj.fwdApply(); }));
  out.push(show(function () { return obj.fwdApply(1, 2, 3, 4, 5, 6, 7, 8, 9); }));
  out.push(show(function () { return obj.fwdCount(); }) + '|' + show(function () { return obj.fwdCount(1); }) + '|' + show(function () { return obj.fwdCount(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12); }));
  out.push(show(function () { return fwdApply.call(7, 1, 2); }));
  out.push(show(function () { return fwdApply.call('s', 1, 2); }));
  out.push(show(function () { return fwdApply(1, 2); }));
  out.push(show(function () { return fwdThis.call(3) + fwdThis.call(null) + fwdThis.call(undefined) + fwdThis.call('x') + fwdThis.call({}); }));
  out.push(show(function () { return fwdAlloc(5) + ':' + fwdAlloc(); }));
  fwdTarget = Math.max;
  out.push(show(function () { return fwdDyn(1, 9, 3); }));
  fwdTarget = function () { throw new RangeError('boom'); };
  out.push(show(function () { return fwdDyn(1, 2); }));
  fwdTarget = 5;
  out.push(show(function () { return fwdDyn(1, 2); }));
  fwdTarget = undefined;
  out.push(show(function () { return fwdDyn(1, 2); }));
  fwdTarget = { apply: function () { return 'own apply'; } };
  out.push(show(function () { return fwdDyn(1, 2); }));
  fwdTarget = target;
  out.push(show(function () { return fwdDyn.call(obj, 4, 5); }));
  var origApply = Function.prototype.apply;
  Function.prototype.apply = function (a, b) { return 'patched:' + (b ? b.length : -1); };
  out.push(show(function () { return obj.fwdApply(1, 2, 3); }));
  Function.prototype.apply = origApply;
  out.push(show(function () { return obj.fwdApply(2, 2); }));
  for (i = 0; i < 3000; i++) obj.fwdApply(i, 1);
  out.push(show(function () { return obj.fwdApply(3, 3); }));
  var deep = 0;
  function recur() { deep++; return deep > 50 ? deep : recur.apply(this, arguments); }
  out.push(show(function () { return recur(1, 2); }));
}
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
