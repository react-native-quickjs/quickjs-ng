// A string compared with several constant ones: the same answer whatever the string is made of.
var print = globalThis.print || console.log;
function kind(t) {
    switch (t) {
    case "div": return 1; case "span": return 2; case "a": return 3; case "1": return 4; case "textarea": return 5; case "\u4e2d": return 6;
    case "annotation-xml": return 7; case "": return 8; case "font-face": return 9; case "constructor": return 10; case "12345678901": return 11;
    default: return 0;
    }
}
function chain(t) { if (t === "x1") return "p"; if ("y2" === t) return "q"; if (t !== "z3") { if (t === "w4") return "r"; return "s"; } return "t"; }
function kept(t, o) { var r = t === "left", s = t === "right", u = t === "up"; o.r = r; o.s = s; o.u = u; return r || s || u; }
function looped(l, t) { var n = 0; for (var i = 0; i < l; i++) { if (t === "aa") n += 1; else if (t === "bb") n += 2; else if (t === "cc") n += 3; else n += 4; } return n; }
function late(t, f) { if (t === "one") return f(1); if (t === "two") return f(2); if (t === "three") return f(3); if (t === "four") return f(4); return f(t); }
var made = i => ["d" + "iv", "sp".concat("an"), "xax"[1], String(1), "text" + "area".slice(0), String.fromCharCode(0x4e2d), ["annotation", "xml"].join("-"),
    "abc".slice(3), "a font-face b".slice(2, 11), "construct" + (i % 2 ? "or" : "or"), "1234567" + "8901", "other" + i, "di", "divx", "spam", "\u4e2e", "Div"];
var names = ["div", "span", "a", "1", "textarea", "\u4e2d", "annotation-xml", "", "font-face", "constructor", "12345678901", "nothing", null, undefined, 1, 1.5, true, Symbol("div"), {}, [], Object("div"), 12345678901, NaN];
var a = [], b = [], c = "", o = {}, d = 0, e = "", big = "div".padEnd(3) + "";
for (var i = 0; i < 6000; i++) {
    var m = made(i), k = i % 17; a[k] = (a[k] || 0) + kind(m[k]);
    k = i % 23; b[k] = (b[k] || 0) + kind(names[k]);
    if (i > 5990) c += chain(["x1", "y" + 2, "z3", "w" + (i > 0 ? 4 : 5), "v", i][i % 6]);
    else chain("x" + i % 9), chain("z3");
    kept(["left", "ri" + "ght", "up", "down", 7][i % 5], o); d += o.r + 2 * o.s + 4 * o.u;
    if (i % 30 === 0) e += looped(20, ["aa", "b" + "b", "cc", 5][i / 30 % 4]);
    if (i > 5980) e += late(["one", "tw" + "o", "three", "f" + "our", "five"][i % 5], x => x); else late(i % 2 ? "one" : "nine", x => x);
}
print(a.join(), b.join(), c, d, e.length, e.slice(-40));
