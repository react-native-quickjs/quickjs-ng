var TRAIN = false;
function Item(k, next) { this.k = k; this.next = next; this.tag = "t" + k; }
function tree(d, k) { return d == 0 ? [k, k + 1, "s" + k] : { l: tree(d - 1, k), r: tree(d - 1, k + 1) }; }
function weigh(t) { if (!t) return 1; return t.r ? weigh(t.l) + weigh(t.r) : t[0] + t[1] + t[2].length; }
/* a value taken out of its holder stays live across the turns that drop the rest */
function churn(n, keep) {
  var s = 0, i, held = null, prev = null, last = "", list = null;
  for (i = 0; i < n; i++) {
    var t = tree(3, i); s = (s + weigh(t)) | 0;
    if (i % 5 == 0) { held = t.l; t.l = null; }
    if (held) s = (s + weigh(held)) | 0;
    list = new Item(i, i % 64 == 0 ? null : list); s = (s + list.tag.length + (list.next ? list.next.k : 0)) | 0;
    last = last.length > 200 ? "" : last + list.tag; if (i % 7 == 0) keep[i % 16] = { t: t, s: last, f: function () { return t; } };
    prev = keep[(i * 3) % 16]; if (prev && prev.f) s = (s + prev.s.length + (prev.f() === prev.t ? 1 : 1000)) | 0;
    if (i % 11 == 0) { var c = { a: null, b: tree(1, i) }; c.a = c; }
  }
  return s + last.length;
}
var out = [], i, a = 0, keep = [];
for (i = 0; i < 12; i++) a = (a + churn(700, keep)) | 0;
out.push("train " + a);
if (!TRAIN) {
  for (i = 0; i < 12; i++) out.push(churn(400 * i + 1, i & 1 ? keep : []));
  var big = []; for (i = 0; i < 400; i++) big.push(tree(4, i));
  out.push(churn(3000, big)); out.push(big.reduce(function (x, t) { return x + weigh(t.t || t); }, 0));
}
globalThis.result = out.join("\n");
