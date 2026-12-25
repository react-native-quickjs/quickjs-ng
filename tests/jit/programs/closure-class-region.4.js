var TRAIN = true; 
var Table = (function () {
  function hash(key) {
    var t = typeof key, h = 0, i;
    if (t === "undefined") return 0;
    if (t === "object" && !key) return 1;
    if (t === "number") return key | 0;
    if (t === "string") { for (i = 0; i < key.length; ++i) h = (h * 31 + key.charCodeAt(i)) | 0; return h; }
    return 7;
  }
  function same(a, b) { return typeof a !== typeof b ? false : a == b; }
  function Entry(key, h, value) { this._key = key; this._value = value; this._hash = h; this._next = null; }
  Entry.prototype = { get key() { return this._key; } };
  function Other(key, h, value) { this._next = null; this._hash = h; this._value = value; this._key = key; this.more = 1; }
  function Table(n) { this._data = new Array(n); this._n = 0; }
  Table.prototype = {
    find: function (key, index, h) {
      var e = this._data[index];
      while (e && (e._hash !== h || !same(key, e._key))) e = e._next;
      return e;
    },
    add: function (key, index, h) { var e = new Entry(key, h, null); e._next = this._data[index]; this._data[index] = e; this._n++; return e; },
    put: function (key, value) {
      var h = hash(key), index = h & (this._data.length - 1), e = this.find(key, index, h), r;
      if (!e) e = this.add(key, index, h);
      r = e._value; e._value = value; return r;
    },
    get: function (key) { var h = hash(key), e = this.find(key, h & (this._data.length - 1), h); return e ? e._value : null; },
    entry: function (key) { var h = hash(key); return this.find(key, h & (this._data.length - 1), h); },
    swap: function () { Entry = Other; }
  };
  return Table;
})();
function fill(n, size) { var t = new Table(size), i; for (i = 0; i < n; i++) t.put(i, i * 3); return t; }
function sum(t, n, r) { var s = 0, i, j; for (j = 0; j < r; j++) for (i = 0; i < n; i++) s = (s + t.get(i)) | 0; return s; }
function keys(t, ks) { var s = "", i; for (i = 0; i < ks.length; i++) { s += String(t.put(ks[i], i)) + ","; s += String(t.get(ks[i])) + ";"; } return s; }
function run(n) { var t = new Table(1024), i, j, s = 0; for (i = 0; i < n; i++) t.put(i, i * 3); for (j = 0; j < 4; j++) for (i = 0; i < n; i++) s = (s + t.get(i)) | 0; return s; }
var out = [], a = 0, i, t;
for (i = 0; i < 12; i++) a = (a + run(3000)) | 0;
for (i = 0; i < 12; i++) { t = fill(600, 256); a = (a + sum(t, 600, 3)) | 0; }
out.push("train " + a);
if (!TRAIN) {
  var tr = function (f) { try { return String(f()); } catch (e) { return "throws " + e.constructor.name + " " + e.message; } };
  var odd = ["a", "bb", "a", "", "\u4e00x", null, undefined, true, false, 1.5, -0, NaN, 4294967297, 10n, Symbol.iterator, {}, function () {}, [1], "bb"];
  t = fill(40, 16);
  out.push(tr(() => keys(t, odd)));
  out.push(tr(() => keys(t, odd)));
  t = fill(40, 16); t.entry(3).extra = 1; t.entry(35).extra = 2;
  out.push(tr(() => sum(t, 45, 2)) + " " + tr(() => fill(5, 16).get("x")));
  delete t.entry(5)._value; delete t.entry(20)._next; t.entry(20)._next = null;
  out.push(tr(() => sum(t, 45, 2)));
  t = fill(40, 16); Object.defineProperty(t.entry(37), "_value", { get() { out.push("get"); return 5; }, set(v) { out.push("set " + v); } });
  out.push(tr(() => sum(t, 40, 1)) + tr(() => t.put(37, 8)));
  t = fill(40, 16); Object.freeze(t.entry(38));
  out.push(tr(() => t.put(38, 1)) + tr(() => t.get(38)));
  t = fill(40, 16); Object.defineProperty(t.entry(36), "_next", { get() { out.push("next"); return null; } });
  out.push(tr(() => sum(t, 40, 1)));
  t.swap();
  out.push(tr(() => run(2000)) + " " + tr(() => sum(t, 40, 1)) + " " + tr(() => t.put(100, 1)) + tr(() => t.get(100)) + tr(() => t.get(4)));
  t = fill(500, 64);
  out.push(tr(() => sum(t, 520, 2)) + " " + tr(() => keys(t, odd)));
}
var text = out.join("\n"), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
print(text);
