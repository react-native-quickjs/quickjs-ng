// Strings of one character compared with one another and with constants, in every way they are made.
var log = typeof console !== "undefined" ? console.log : print;
var S = ["", "abc", "b", "\u00e9\u4e2db\ud834\udf06", "zzzb", "\u0162b"], n = 0, m = 0;
function at(s, i) { return s.charAt(i) === "b" ? 1 : 0; }
function never(s, i) { return ("bb" == s.charAt(i) ? 1 : 0) + (s.charAt(i) !== "\ud834\udf06" ? 2 : 0); }
function empty(s, i) { return s.charAt(i) === "" ? 1 : 0; }
function wide(s, i) { return (s.charAt(i) === "\u4e2d" ? 1 : 0) + (s[i] === "\u0162" ? 2 : 0) + (s[i] != "\u0062" ? 4 : 0); }
function both(s, t, i) { return (s.charAt(i) == t.charAt(i) ? 1 : 0) + (s[i] !== t[i] ? 2 : 0); }
function sw(s, i) { switch (s[i]) { case "a": return 1; case "b": return 2; case "\u4e2d": return 3; case "zz": return 4; case undefined: return 5; default: return 6; } }
function code(i) { return (String.fromCharCode(i) === "A" ? 1 : 0) + (String.fromCharCode(i) === String.fromCharCode(i & 0xffff) ? 2 : 0); }
function keep(s, i) { var c = s[i], r = c === "b" ? "yes" : "no"; if (i === 3) r += c; return r + (c === "b" ? c : ""); }
function it(s) { var k = 0; for (var c of s) if (c === "b" || c == "\u4e2d" || c === "\ud834\udf06") k++; return k; }
var out = "";
for (var q = 0; q < 300; q++) {
    out = "";
    for (var s of S) { out += it(s); for (var i = 0; i < s.length + 1; i++) { out += at(s, i) + "," + never(s, i) + "," + empty(s, i) + "," + wide(s, i) + "," + sw(s, i) + "," + keep(s, i); for (var t of S) out += both(s, t, i); } }
    out += code(65) + code(66) + code(65 + 65536) + code(-1) + code(q);
}
var h = 0; for (var i = 0; i < out.length; i++) h = (Math.imul(h, 31) + out.charCodeAt(i)) | 0;
log(h, out.length, out.slice(0, 200));
