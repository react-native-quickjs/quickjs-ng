var TRAIN = true; 
function codes(str) { var a = []; for (var i = 0, n = str.length; i < n; ++i) a[i] = str.charCodeAt(i); return a; }
function build(n, k) { var l = '', r = ''; for (var i = 0; i < n; i++) { l = l + 'left part of the text ' + k; r = 'right part of the text ' + i + r; } return l + r; }
function hash(a) { var h = 7; for (var i = 0; i < a.length; i++) h = (h * 31 + a[i]) | 0; return h; }
var out = [], t = 0;
for (var r = 0; r < 400; r++) t = (t + hash(codes(build(20, r)))) | 0;
out.push('train ' + t);
if (!TRAIN) (0, eval)(`
var w = build(30, '\\u1234') + build(30, 'x'); out.push('wide ' + hash(codes(w)) + ' ' + w.length + ' ' + (w === build(30, '\\u1234') + build(30, 'x')));
var keep = []; for (var k = 0; k < 200; k++) { var s = build(12, k); keep.push(s, s + build(12, 'q')); codes(s); } var junk = []; for (k = 0; k < 30000; k++) junk[k % 99] = 'g' + k;
var h = 0; for (k = 0; k < keep.length; k++) h = (h + hash(codes(keep[k]))) | 0; out.push('kept ' + h);
out.push('empty ' + codes('').length + ' ' + codes('' + '').length + ' ' + ('ab' + build(20, 1)).charCodeAt(99999));
out.push('odd ' + codes({ length: 2, charCodeAt: function (i) { return i + 5; } }).join()); out.push('after ' + hash(codes(build(20, 3))));
`);
globalThis.result = out.join('\n');
