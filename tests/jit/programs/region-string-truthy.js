var xs = [{ type: "a" }, { type: "" }, { type: "ccc" }, { type: "bb" }, { type: "" }, { type: "d" }];
function Q(t) { this.t = t; }
var bag = [];
function cnt(arr) {
  var h = 0, k;
  for (k = 0; k < arr.length; k++) {
    var t = arr[k].type;
    if (!t) h += 1;
    if (t) h += 2;
    var q = new Q(t);
    if (q.t) h += 4;
    bag.push(q);
  }
  return h;
}
var out = [], s = 0, i;
for (i = 0; i < 2000; i++) s = (s + cnt(xs)) | 0;
out.push("strings " + s);
var r1 = "ro"; r1 += "pe"; var r2 = "\u0101";
out.push(String(cnt([{ type: r1 }, { type: r2 }, { type: "x" + r1 }, { type: NaN }, { type: -0 }, { type: 2.5 }, { type: 7n }, { type: Symbol.iterator }])));
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
