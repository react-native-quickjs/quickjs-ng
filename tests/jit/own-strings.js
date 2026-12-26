// Strings that a loop appends to a variable of an outer function: a string somebody else has never changes.
var print = globalThis.print || console.log;
function sink() { var e = ""; return { push(l) { return null !== l && (e += l), true; }, get() { return e; }, set(v) { e = v; } }; }
function fill(s, parts, from) { for (var i = from; i < parts.length - 1; i++) s.push(parts[i]); }
var parts = []; for (var i = 0; i < 40; i++) parts.push(i % 7 === 3 ? null : "<" + i + ">");
var seen = [], sums = 0;
for (var r = 0; r < 400; r++) {
    var s = sink(), before = [];
    for (var k = 0; k < 6; k++) { fill(s, parts, k); before.push(s.get()); }
    for (k = 1; k < 6; k++) if (!before[k].startsWith(before[k - 1]) || before[k].length <= before[k - 1].length) throw "changed " + r + " " + k;
    sums += before[0].length * 3 + before[5].length; if (r % 100 === 99) seen.push(before[2]);
}
print(sums, seen.length, seen[0] === seen[3], seen[0].length, seen[0].slice(-9));
// the old value is kept in the same loop
function kept(n) { var t = "", old = [], add = x => { t += x; }; for (var i = 0; i < n; i++) { if (i % 50 === 0) old.push(t); add("ab" + (i & 7)); } return old.map(x => x.length).join() + "/" + t.length; }
function held(n) { var t = "x".repeat(80), h = "", add = x => { t += x; }, l = 0; for (var i = 0; i < n; i++) { h = t; add("yz"); l += h.length; } return l + " " + h.length + " " + t.length; }
function same(n) { var t = "q".repeat(70), add = x => { t += x; }; for (var i = 0; i < n; i++) add(i < 4 ? t : "."); return t.length; }
function two(n) { var t = "", u = "", a = x => { t += x; }, b = x => { u += x; }; for (var i = 0; i < n; i++) { a("1"); b("22"); if (i % 90 === 89) u = t; } return t.length + " " + u.length + " " + u.slice(-3); }
function alias(n) { var t = "", w = "", add = x => { t += x; }, copy = () => { w = t; }; for (var i = 0; i < n; i++) { add("-" + i); if (i === n >> 1) copy(); } return w.length + " " + t.length; }
function wide(n) { var t = "", add = x => { t += x; }; for (var i = 0; i < n; i++) add(i === n - 9 ? "\u4e00" : "a"); return t.length + " " + t.charCodeAt(n - 9) + " " + t.charCodeAt(n - 1); }
function lengths(from) { var t = from, w = [], add = x => { t += x; }; for (var i = 0; i < 90; i++) w.push("0123456789abcdefghijklmnopqrstuvwxyz<>&;".slice(0, i % 41)); for (var k = 0; k < 4; k++) for (i = 0; i < w.length; i++) add(w[i]); var h = 0; for (i = 0; i < t.length; i++) h = h * 31 + t.charCodeAt(i) | 0; return t.length + " " + h; }
function mixed(n) { var t = "", add = x => { t += x; }; for (var i = 0; i < n; i++) add(i % 3 ? "s" : i); return t.length; }
function nested(n) { var t = "", add = x => { t += x; }, l = []; for (var i = 0; i < 5; i++) { for (var j = 0; j < n; j++) add("n"); l.push(t); } return l.map(x => x.length).join(); }
function thrown(n) { var t = "", add = x => { t += x; }, a = []; for (var k = 0; k < 3; k++) try { for (var i = 0; ; i++) add(i < n ? "e" : null.x); } catch (e) { a.push(t); } return a.map(x => x.length).join(); }
for (r = 0; r < 60; r++) var out = [kept(300), held(300), same(300), two(300), alias(300), wide(300), mixed(300), nested(100), thrown(90), lengths(""), lengths("\u20ac")];
print(out.join("; "));
