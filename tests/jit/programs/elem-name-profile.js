var root = { body: [{ v: 1 }, { v: 2 }, { v: 3 }], head: { v: 4 } };
function walk(o, ks) { for (var j = 0; j < ks.length; j++) o = o[ks[j]]; return o; }
var paths = [["body", 0, "v"], ["body", 2, "v"], ["head", "v"], ["body", 1]];
var out = [], s = 0, i;
for (i = 0; i < 4000; i++) { var r = walk(root, paths[i & 3]); s = (s + (typeof r === "number" ? r : r.v)) | 0; }
out.push("walk " + s);
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
