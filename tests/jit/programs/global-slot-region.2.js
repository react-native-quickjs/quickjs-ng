var TRAIN = true; 
globalThis.gA = 1; globalThis.gB = 0.5; globalThis.gC = 7; globalThis.gD = 'x'; globalThis.gE = null; globalThis.gF = { k: 1 };
function bump(x) { gC = (gC ^ x) & 1023; return gC + gA; }
function loop(n) {
  var i, h = 0;
  for (i = 0; i < n; i++) {
    gA = (gA + i) | 0;
    gB = gB + 0.25;
    h = (h * 31 + bump(i) + (gB | 0)) | 0;
    if ((i & 15) === 0) gD = (i & 16) ? 'va' : 'vb';
    if ((i & 7) === 0) gE = i & 1 ? gF : null;
  }
  return h + ':' + gD + ':' + (gE === null ? 'n' : gE.k);
}
function loopStrict(n) {
  'use strict';
  var i, h = 0;
  for (i = 0; i < n; i++) { gA = (gA + 3) | 0; h = (h + bump(gA)) | 0; }
  return h;
}
var out = [], t = 0, i;
for (i = 0; i < 400; i++) t = (t + loop(200).length + loopStrict(200)) | 0;
out.push('train ' + t);
if (!TRAIN) {
  function show(f) { try { return String(f()); } catch (e) { return 'E:' + e.name; } }
  out.push(show(function () { return loop(300); }));
  Object.defineProperty(globalThis, 'gA', { writable: false });
  out.push(show(function () { return loop(300); }) + '|' + gA);
  out.push(show(function () { return loopStrict(300); }) + '|' + gA);
  Object.defineProperty(globalThis, 'gB', { get: function () { return 2.5; }, set: function (v) { out.push('set ' + v); }, configurable: true });
  out.push(show(function () { return loop(40); }));
  delete globalThis.gC;
  out.push(show(function () { return loop(40); }));
  out.push(show(function () { return loopStrict(40); }));
  globalThis.gC = 11;
  out.push(show(function () { return loop(40); }));
  gF = { k: 9 }; gD = 5;
  out.push(show(function () { return loop(40); }));
  globalThis.gA = 'str';
  out.push(show(function () { return loop(40); }));
  Object.defineProperty(globalThis, 'gE', { writable: false }); Object.defineProperty(globalThis, 'gD', { writable: false });
  out.push(show(function () { return loop(40); }) + '|' + show(function () { return loopStrict(40); }));
}
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
