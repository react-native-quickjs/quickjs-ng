// Names joined of two names, used as properties: again and again, before and after there is such a property, with many pairs; and all matches of one character.
function get(o, k) { return o["visit" + k]; }
function call(o, k, v) { return o["visit" + k](v); }
function put(o, k, v) { o["visit" + k] = v; }
function join(a, b) { return a + b; }
var out = [], i, j;
class V { visitA(v) { return "A" + v; } visitB(v) { return "B" + v; } get visitC() { return "C" + this.n; } constructor(n) { this.n = n; } }
class W extends V { visitA(v) { return "W" + super.visitA(v); } }
var names = Object.keys({ A: 1, B: 1 }), objs = [new V(1), new W(2)];
for (i = 0; i < 3000; i++) { var r = call(objs[i & 1], names[i >> 1 & 1], i); if (i % 500 < 4) out.push(r); }
for (i = 0; i < 600; i++) { r = get(objs[i & 1], "C"); if (i % 200 == 0) out.push(r); }
var late = {}, k = Object.keys({ Later: 0 })[0];
for (i = 0; i < 400; i++) { r = get(late, k); if (i == 300) late["vis" + "itLater"] = "now"; if (i % 100 < 2 || i > 298 && i < 303) out.push(String(r)); }
delete late.visitLater;
out.push(String(get(late, k)));
var many = {}, ks = [];
for (i = 0; i < 700; i++) ks.push(Object.keys({ ["k" + i]: 1 })[0]);
for (j = 0; j < 4; j++) for (i = 0; i < ks.length; i++) { put(many, ks[i], i + j); if (get(many, ks[i]) !== i + j) out.push("bad" + i); }
out.push(Object.keys(many).length, Object.keys(many)[699]);
var s = 0;
for (i = 0; i < 5000; i++) { var t = join(ks[i % 10], ks[i % 7]); s += t.length; if (i % 1000 == 3) out.push(t); t += "!"; if (join(ks[i % 10], ks[i % 7]) + "!" !== t) out.push("changed"); }
out.push(s, join("", ks[3]), join(ks[4], ""), join("1", "2") * 2, join("a", "b") === "ab");
function lines(text) { var m = text.match(/\n/g); return m ? m.length : -1; }
var text = "";
for (i = 0; i < 1500; i++) { text += i % 7 ? "ab\n" : "c"; if (i % 100 == 0) { r = lines(text); out.push(r, RegExp.lastMatch === "\n", RegExp.leftContext.length, RegExp.rightContext.length); } }
var m = text.match(/\n/g); m[1] = "x"; m.push("y"); out.push(m.length, m[0] === "\n", m[1], m[2] === "\n", m.at(-1), Array.isArray(m), Object.keys(m).length);
out.push(JSON.stringify("a-b-c".match(/-/g)), "abc".match(/-/g), "a\u20acb\u20ac".match(/\u20ac/g).length, "abc".match(/\u20ac/g), "aAa".match(/a/gi).length, "x.y.z".match(/\./g).join());
out.push("k=v; w=x".match(/\w=\w/g).join("|"), "aaa".match(/a?/g).length, "one two three".match(/\w+/g).map(function (w) { return w.length; }).join());
var g = /-/g; g.lastIndex = 3; out.push("a-b-c".match(g).length, g.lastIndex);
if (typeof print === "undefined") print = console.log;
print(out.join("\n"));
