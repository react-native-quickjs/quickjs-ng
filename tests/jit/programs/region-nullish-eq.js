var xs = [{ type: "a" }, { type: "b" }, { type: undefined }, { type: "a" }, { type: undefined }, { type: null }];
var seen = new Set();
function Q(t) { this.t = t; }
var bag = [];
function cnt(arr, w) {
  var h = 0, k;
  for (k = 0; k < arr.length; k++) {
    var t = arr[k].type;
    if (t === w) h += 1;
    if (t == w) h += 2;
    if (t !== w) h += 4;
    if (t != w) h += 8;
    if (seen.has(t)) h += 16;
    var q = new Q(t);
    if (q.t === w) h += 32;
    bag.push(q);
  }
  return h;
}
var out = [], s = 0, i;
seen.add("a");
for (i = 0; i < 2000; i++) s = (s + cnt(xs, (i & 1) ? "a" : "b")) | 0;
out.push("strings " + s);
var ws = [1.5, NaN, -0, Symbol.iterator, 10n, 0, "", false, true, null, undefined, {}];
for (i = 0; i < ws.length; i++) out.push(String(cnt(xs, ws[i])));
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
