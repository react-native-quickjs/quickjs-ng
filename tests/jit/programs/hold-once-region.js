var TRAIN = false;
function Item(k) { this.k = k; this.sub = { k: k + 1, s: "s" + k }; }
function Box(k) { this.item = new Item(k); this.list = [new Item(k + 2), new Item(k + 4)]; }
var junk = [], cell = null;
/* the callees loop, so a region calls them out of line; each drops what the caller reads and makes objects that take the freed memory */
function churn(n) { for (var i = 0; i < n; i++) junk[i & 15] = { k: -i, s: "j" + i, sub: null }; return n; }
function dropItem(b, n) { for (var i = 0; i < n; i++) { b.item = null; junk[i & 15] = new Item(-i); } return n; }
function dropSub(it, n) { for (var i = 0; i < n; i++) { it.sub = { k: -9, s: "gone" }; junk[i & 15] = { k: -i }; } return n; }
function dropList(b, n) { for (var i = 0; i < n; i++) { b.list[i & 1] = null; junk[i & 15] = new Item(-i); } return n; }
function dropCell(n) { for (var i = 0; i < n; i++) { cell = null; junk[i & 15] = new Item(-i); } return n; }
function straight(v) {
  var s = 0, i;
  for (i = 0; i < v.length; i++) { var b = v[i], it = b.item; s += dropItem(b, 3); var sub = it.sub; s += dropSub(it, 3); s += churn(4); s += it.k + sub.k + sub.s.length; s += churn(3); s += it.k * 3 + sub.k; }
  return s;
}
function arm(b, w) { var it = b.item, s = 0; if (w & 1) s += dropItem(b, 2); else s += 1; if (w & 2) s += dropItem(b, 3); s += churn(3); var c = it; s += churn(2); return s + it.k + c.k; }
function inner(b, n) { var it = b.item, s = 0, i, j; for (i = 0; i < n; i++) { for (j = 0; j < 2; j++) { s += dropItem(b, 2); s += it.k; } s += churn(3) + it.sub.k; } s += churn(4); return s + it.k; }
function carried(b, n) { var p = b.item, s = 0, i; for (i = 0; i < n; i++) { var q = p; s += dropItem(b, 2); b.item = new Item(i); p = b.item; s += dropItem(b, 2); s += q.k + p.k; s += churn(2); s += q.sub.k + p.sub.k; } return s; }
function elems(b) { var x = b.list[0], y = b.list[1], s = dropList(b, 4); s += churn(3) + x.k; s += churn(3) + y.k; return s + x.sub.k + y.sub.s.length; }
function closed(k) { cell = new Item(k); var c = cell, s = dropCell(2); s += churn(3) + c.k; s += churn(2) + c.sub.k; return s; }
function all(k) { return straight([new Box(k), new Box(k + 1)]) + 3 * arm(new Box(k), k) + 5 * inner(new Box(k), 3) + 7 * carried(new Box(k), 4) + 11 * elems(new Box(k)) + 13 * closed(k); }
var out = [], i, a = 0;
for (i = 0; i < 6000; i++) a = (a + all(i & 1023)) | 0;
out.push("train " + a);
if (!TRAIN) {
  for (i = 0; i < 12; i++) out.push([straight([new Box(i), new Box(i + 7), new Box(i + 9)]), arm(new Box(i), i), inner(new Box(i), i), carried(new Box(i), i), elems(new Box(i)), closed(i)].join());
  /* longer than the owned list's first buffer: back edges drop what the loop added */
  out.push(inner(new Box(5), 3000), carried(new Box(6), 3000));
}
globalThis.result = out.join("\n");
