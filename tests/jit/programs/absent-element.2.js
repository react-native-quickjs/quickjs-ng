var TRAIN = true; 
function Table(n) { this.data = new Array(n); this.size = 0; }
Table.prototype = {
  find: function (i) { var e = this.data[i]; while (e && e.key !== i) e = e.next; return e; },
  put: function (i, v) {
    var e = this.find(i);
    if (!e) { e = { key: i, value: v, next: null }; this.data[i] = e; this.size++; }
    e.value = v;
    return e;
  },
  sum: function () { var s = 0, i; for (i = 0; i < this.data.length; i++) { var e = this.data[i]; if (e) s = (s + e.value) | 0; else s = (s + 1) | 0; } return s; }
};
function fill(n, k) { var t = new Table(n), i; for (i = 0; i < k; i++) t.put(i, i * 3); return t; }
function read(a, i) { var v = a[i]; return v === undefined ? 'u' : typeof v === 'object' ? 'o' + v.value : String(v); }
function store(a, i, v) { a[i] = v; return a.length; }
function show(a) { var s = a.length + ':', i; for (i = -1; i < 6; i++) s += read(a, i) + ','; return s; }
function attempt(f) { try { return f(); } catch (e) { return e.name; } }
function strictStore(a, i, v) { 'use strict'; a[i] = v; return a.length; }
var out = [], i, a;
for (i = 0; i < 400; i++) { var t = fill(40, 25); if (i % 100 === 0) out.push(t.sum() + ' ' + t.size + ' ' + t.data.length); }
for (i = 0; i < 4000; i++) { a = new Array(6); store(a, 0, 1); store(a, 1, 2); strictStore(a, 2, 3); read(a, i % 6); }
out.push(show(a));
if (!TRAIN) {
  var holes = [1, , 3]; out.push(show(holes));
  delete a[1]; out.push(show(a));
  out.push(read(a, '7') + read(a, 'length') + read(a, 1.5) + read(a, 4294967295));
  class Sub extends Array { get 4() { return 'sub'; } }
  var sub = new Sub(6); sub[0] = 1; out.push(show(sub));
  var np = [1]; Object.setPrototypeOf(np, { 3: 'np' }); out.push(show(np));
  var nul = [1]; Object.setPrototypeOf(nul, null); out.push(show(nul));
  var own = [1]; own.x = 1; out.push(show(own));
  var fz = new Array(4); fz[0] = 1; Object.freeze(fz);
  out.push(attempt(function () { return strictStore(fz, 1, 9); }) + show(fz));
  var ne = new Array(4); ne[0] = 1; Object.preventExtensions(ne);
  out.push(attempt(function () { return strictStore(ne, 1, 9); }) + show(ne));
  for (n = 1; n < 12; n++) {   /* some of these have room for one more element, so the store is refused for the array alone */
    var room = new Array(20); for (i = 0; i < n; i++) room[i] = i;
    Object.preventExtensions(room); out.push(attempt(function () { return strictStore(room, n, 9); }) + read(room, n));
  }
  var ap = []; Object.defineProperty(ap, 3, { get: function () { return 'slow'; }, configurable: true });
  var viaArray = [1]; Object.setPrototypeOf(viaArray, ap); out.push(show(viaArray));
  for (n = 1; n < 12; n++) {   /* appends at the length: with room and without, then with a length that may not grow */
    var end = [], j; for (j = 0; j < n; j++) out.push(store(end, j, j) + read(end, j));
    Object.defineProperty(end, 'length', { writable: false }); out.push(attempt(function () { return strictStore(end, n, 9); }) + store(end, n, 9) + read(end, n));
  }
  var ro = new Array(2); ro[0] = 1; Object.defineProperty(ro, 'length', { writable: false });
  out.push(attempt(function () { return strictStore(ro, 1, 9); }) + attempt(function () { return strictStore(ro, 2, 9); }) + show(ro));
  var big = new Array(5000), n = 0; for (i = 0; i < 5000; i++) n += store(big, i, { value: i }); out.push(n + ' ' + read(big, 4999) + ' ' + read(big, 5000));
  Array.prototype[3] = 'ap'; out.push(show([1]) + show(new Array(6)) + show(holes)); Array.prototype.length = 0; out.push(show([1]));
  out.push(fill(9, 4).sum());
  Object.prototype[4] = 'op'; out.push(show([1]) + show(new Array(6))); delete Object.prototype[4]; out.push(show([1]));
  var log = '';
  Object.defineProperty(Array.prototype, '2', { configurable: true, get: function () { return 'get'; }, set: function (v) { log += 'set' + v; } });
  var g = new Array(6); store(g, 0, 1); store(g, 1, 1); store(g, 2, 7); out.push(show(g) + log);
}
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
print(text);
