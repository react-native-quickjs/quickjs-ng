var TRAIN = true; 
function Item(k) { this.k = k; this.sub = { k: k + 1 }; }
function Box(k) { this.list = [new Item(k + 2), new Item(k + 4)]; }
function fill(n, k) { var a = new Array(n); for (var i = 0; i < n; i++) a[i] = new Item(k + i); return a; }
function app(n, k) { var a = []; for (var i = 0; i < n; i++) a[i] = new Item(k + i); return a; }
function sum(a) { var s = 0; for (var i = 0; i < a.length; i++) s += a[i].k + a[i].sub.k; return s; }
function drop(b, n) { for (var i = 0; i < n; i++) b.list[i] = null; return n; }
function clear(k) { var b = new Box(k), x = b.list[0]; b.list[0] = null; b.list[1] = x; return b.list[1].sub.k; }
function all(k) {
  var a = fill(4, k), b = app(5, k), s = sum(a) + sum(b);
  a[1] = b[2]; b[0] = a[3]; a[2] = a[1]; b[4] = new Item(k);
  return s + sum(a) * 3 + sum(b) + drop(new Box(k), 1) + drop(new Box(k), 2) + clear(k);
}
var out = [], i, a = 0;
for (i = 0; i < 20000; i++) a = (a + all(i & 1023)) | 0;
out.push("train " + a);
if (!TRAIN) for (i = 0; i < 12; i++) out.push(all(i));
globalThis.result = out.join("\n");
