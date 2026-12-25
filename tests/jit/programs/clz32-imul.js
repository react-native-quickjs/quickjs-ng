var TRAIN = false;
function pick(x) { return 31 - Math.clz32(x); }
function mix(a, b) { return Math.imul(a, b) + Math.clz32(a | 1); }
function loop(n, v) { var i, h = 0; for (i = 0; i < n; i++) h = (h * 31 + pick(v + i) + mix(i, v)) | 0; return h; }
var out = [], i;
out.push('train ' + loop(5000, 7));
if (!TRAIN) {
  function show(f) { try { return String(f()); } catch (e) { return 'E:' + e.name + ':' + e.message; } }
  var vals = [0, 1, -1, 2147483647, -2147483648, 4294967295, 4294967296, 4294967297, 1.5, -1.5, 0.5, NaN, Infinity, -Infinity, '12', 'x', null, undefined, true, { valueOf: function () { return 9; } }, 2 ** 53, -(2 ** 31) - 1];
  var k, j;
  for (k = 0; k < vals.length; k++) {
    out.push(show(function () { return pick(vals[k]); }));
    for (j = 0; j < vals.length; j++) out.push(show(function () { return mix(vals[k], vals[j]); }));
  }
  out.push(loop(3000, 11) + ':' + loop(3000, -5) + ':' + loop(3000, 3000000000));
  var oc = Math.clz32, oi = Math.imul;
  Math.clz32 = function (x) { return 'c' + x; };
  Math.imul = function (a, b) { return 'm' + a + b; };
  out.push(show(function () { return pick(5) + '|' + mix(3, 4); }));
  Math.clz32 = oc; Math.imul = oi;
  out.push(show(function () { return pick(5) + '|' + mix(3, 4); }));
}
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
