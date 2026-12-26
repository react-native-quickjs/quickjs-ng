// strings built up in loops: short and long, of parts cut out of others, with names given out on the way
var p = typeof print === "function" ? print : console.log;
var text = "The quick brown fox\tjumps over <b>the</b> \"lazy\" dog & runs away. ".repeat(3), wide = "ab\u4e2d\u6587cd\u00e9f".repeat(9), out = [], keep = [];
function h(s) { var x = 7, i; for (i = 0; i < s.length; i++) x = (x * 31 + s.charCodeAt(i)) | 0; return s.length + ":" + x; }
function esc(s) { var o = "", last = 0, i; for (i = 0; i < s.length; i++) { var c = s.charCodeAt(i); if (c === 60 || c === 34 || c === 38) { o += s.slice(last, i); o += "&#" + c + ";"; last = i + 1; } } return o + s.slice(last); }
function cut(s, n) { var o = ""; for (var i = 0; i + n <= s.length; i += n) o += s.substring(i, i + n); return o; }
function cut2(s, n) { var o = ""; for (var i = 0; i < s.length; i += n) o += s.substr(i, n); return o; }
function first(s) { var o = ""; for (var i = 0; i < 3; i++) { o += s.slice(i, i + 40); if (i === 1) keep.push(o); } return o; }
function chars(s, n) { var o = ""; for (var i = 0; i < n; i++) o += s[i % s.length]; return o; }
function nums(n) { var o = ""; for (var i = 0; i < n; i++) { o += i; o += ","; } return o; }
function mixed(n) { var o = ""; for (var i = 0; i < n; i++) { o += i % 3 === 0 ? 1.5 : i % 3 === 1 ? null : true; } return o; }
function names(n) { var o = "", m = {}; for (var i = 0; i < n; i++) { o += "k"; m[o] = i; if (i % 5 === 0) keep.push(o); } return o + Object.keys(m).length; }
function reset(n) { var o = "", all = []; for (var i = 0; i < n; i++) { o += "x"; if (i % 7 === 6) { all.push(o); o = ""; } } return all.join("|") + o; }
function twice(s) { var o = ""; for (var i = 0; i < 9; i++) { var t = s.slice(i, i + 3); o += t; o += t; } return o; }
function self(s) { var o = "ab"; for (var i = 0; i < 9; i++) o += o.slice(0, 5); return o; }
function late(s) { var o = ""; for (var i = 0; i < 20; i++) { o += s.slice(i, i + 2); if (o.length === 17) throw o; } return o; }
function eq(a) { var r = ""; for (var i = 0; i < a.length; i++) for (var j = 0; j < a.length; j++) r += a[i] === a[j] ? 1 : a[i] !== a[j] ? 0 : 9; return r; }
var vals = [1, 2, 1, "1", "1a".slice(0, 1), 1.5, 1.5, NaN, null, undefined, true, false, vals, 0, -0, 1n, 1n, 2n];
for (var turn = 0; turn < 400; turn++) {
    var r = [esc(text), esc(wide), cut(text, 1 + turn % 9), cut(wide, 1 + turn % 5), cut2(text, 1 + turn % 70), cut2(wide, 3), first(text), first(wide), chars(text, turn % 150), chars(wide, turn % 90), nums(turn % 40), mixed(turn % 30), names(turn % 40), reset(turn % 50), twice(text), twice(wide), self(), eq(vals)];
    try { late(text); } catch (e) { r.push(typeof e === "string" ? e : "?" + e); }
    if (turn % 40 === 39 || turn < 3) out.push(r.map(h).join(" "));
    if (keep.length > 60) { out.push(h(keep.join("/"))); keep.length = 0; }
}
p(h(out.join("\n"))); p(out[out.length - 1]);
