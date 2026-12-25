var TRAIN = true; 
var NL = String.fromCharCode(10);
function cc6(o, x) { return x + o.v; }
function cc5(o, x) { return cc6(o, x + 1) + o.k; }
function cc4(o, x) { var r = cc5(o, x); return r > 1000000 ? r - 1000000 : r; }
function cc3(o, x) { return cc4(o, x ^ 5) + 1; }
function cc2(o, x) { return cc3(o, x + 2); }
function cc1(o, x) { return cc2(o, x) + o.v; }
function kChain(n) {
  var o = { v: 3, k: 4 }, i, h = 0;
  for (i = 0; i < n; i++) h = (h * 31 + cc1(o, i & 1023)) | 0;
  return h;
}
var out = ['train ' + kChain(20000)];
if (!TRAIN) {
  out.push(kChain(20000));
  /* the cold arm of the chain: a result above the bound, and a receiver whose fields are not numbers */
  var big = { v: 700000, k: 400000 };
  var h = 0, i;
  for (i = 0; i < 50; i++) h = (h * 31 + cc1(big, i)) | 0;
  out.push(h);
  out.push(String(cc1({ v: 'a', k: 'b' }, 1)));
}
var text = out.join(NL), hsh = 0, j;
for (j = 0; j < text.length; j++) hsh = (hsh * 31 + text.charCodeAt(j)) | 0;
globalThis.result = hsh;
print(text);
