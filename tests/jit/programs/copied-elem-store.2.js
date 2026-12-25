"use strict";
var TRAIN = true; 
var stack = [], top = -1;
function push(cur, v) { top++; stack[top] = cur.current; cur.current = v; }
function pop(cur) { if (top < 0) return; cur.current = stack[top]; stack[top] = null; top--; }
function put(a, k, v) { a[k] = v; }
function run(n) {
  var c1 = { current: 0 }, c2 = { current: null }, o = { v: 2 }, h = 0, i;
  stack = []; top = -1;
  for (i = 0; i < n; i++) {
    push(c1, i); push(c2, o); push(c1, i + 0.5);
    h = (h * 31 + (c1.current | 0) + (c2.current === o ? 3 : 1)) | 0;
    pop(c1); pop(c2); pop(c1);
  }
  return h + top;
}
function fill(n, mk) {
  var a = mk(), i, h = 0;
  for (i = 0; i < n; i++) put(a, i % 8, i);
  for (i = 0; i < 8; i++) h = (h * 7 + (a[i] === undefined ? 1 : a[i])) | 0;
  return h;
}
var out = ['train ' + run(6000)];
if (!TRAIN) {
  out.push(run(6000));
  out.push(fill(900, function () { return []; }));
  out.push(fill(900, function () { var a = []; a[5] = 1; return a; }));
  out.push(fill(900, function () { return {}; }));
  var logn = 0;
  Object.defineProperty(Array.prototype, 3, { set: function (v) { logn += v + 1; }, configurable: true });
  out.push(fill(40, function () { return [1, 2]; }), logn);
  delete Array.prototype[3];
  try { out.push(fill(40, function () { return Object.freeze([1, 2, 3]); })); } catch (e) { out.push(e.name); }
  var r = [];
  for (var j = 0; j < 20; j++) { try { put(Object.freeze([1]), 0, j); r.push('no'); } catch (e) { r.push(e.name === 'TypeError' ? 't' : 'x'); } }
  out.push(r.join(''));
  out.push(run(900));
}
var text = out.join('\n'), hsh = 0, i;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
