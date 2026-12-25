function target(f, q, a) { q.pending = a; f.lanes = (f.lanes + a) | 0; return f.lanes; }
var hook = function (i) { };
function loop(n) {
  var f = { lanes: 3 }, q = { pending: 0 }, i, h = 0, d;
  for (i = 0; i < n; i++) {
    d = target.bind(null, f, q);
    hook(i);
    h = (h * 31 + d(i & 7)) | 0;
  }
  return (h + q.pending) | 0;
}
function keep(f, q) { return target.bind(null, f, q); }
var out = [], t = 0, i;
for (i = 0; i < 60; i++) t = (t + loop(3000)) | 0;
var kept = keep({ lanes: 1 }, { pending: 0 });
out.push('train ' + t + ' ' + kept(2) + ' ' + kept(3, 4));
function tr(f) { try { return f(); } catch (e) { return e.constructor.name + ':' + e.message; } }
out.push(loop(50));
var origBind = Function.prototype.bind, nbind = 0;
hook = function (i) { if (i === 5) Function.prototype.bind = function () { nbind++; return origBind.apply(this, arguments); }; };
out.push(loop(50) + ' ' + nbind);
Function.prototype.bind = origBind; hook = function (i) { };
out.push(loop(50));
hook = function (i) { if (i === 7) Object.defineProperty(target, 'length', { value: 9 }); };
out.push(loop(50));
hook = function (i) { if (i === 7) Object.defineProperty(target, 'name', { get: function () { out.push('name read'); return 'zz'; } }); };
out.push(tr(function () { return loop(50); }));
hook = function (i) { };
var oldTarget = target;
target = function (f, q, a) { q.pending = a + 1; return (f.lanes += 2 * a) | 0; };
out.push(loop(50));
target = oldTarget;
hook = function (i) { if (i === 3) target = function (f, q, a) { return a * 1000; }; };
out.push(loop(50));
target = oldTarget; hook = function (i) { };
out.push(tr(function () { var k = keep(null, { pending: 0 }); return k(1); }));
var kk = keep({ lanes: 5 }, { pending: 0 });
out.push(kk(1) + ' ' + kk(2, 3) + ' ' + kk.name + ' ' + kk.length);
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
