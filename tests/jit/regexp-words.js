// Alternatives that are words: which one is taken, in which order they are tried again, and what follows them.
var log = typeof console !== "undefined" ? console.log : print;
var seed = 7;
function rnd(n) { seed = (Math.imul(seed, 1103515245) + 12345) & 0x7fffffff; return (seed >> 8) % n; }
function h(s) { var v = 0; for (var i = 0; i < s.length; i++) v = (Math.imul(v, 31) + s.charCodeAt(i)) | 0; return v; }
var kw = "break case catch continue debugger default do else finally for function if return switch throw try var while with null true false instanceof typeof void delete new in this const class extends export import super yield".split(" ");
var texts = kw.concat(["in", "inst", "instanceof1", "do ", "", "x", "documen", "double", "breakbreak", "\u4e2dfor", "for\u4e2d", "func\u0131on"]);
function all(re) {
    var out = [];
    for (var k = 0; k < 40; k++) for (var i = 0; i < texts.length; i++) { re.lastIndex = 0; var m = re.exec(texts[i]); if (k === 39) out.push(m ? m.index + ":" + m.join("|") : "-"); }
    return h(out.join()) + " " + out.filter(x => x !== "-").length;
}
log(all(new RegExp("^(?:" + kw.join("|") + ")$")), all(new RegExp("\\b(" + kw.join("|") + ")\\b", "g")), all(new RegExp("(?:" + kw.join("|") + ")+$")), all(new RegExp("^(" + kw.join("|") + ")(\\w*)", "u")));
// one word is the beginning of another: the order of the pattern decides
function run(re, s) { var r; for (var i = 0; i < 300; i++) { re.lastIndex = 0; r = re.exec(s); } return JSON.stringify(r); }
log(run(/(a|ab|abc|abcd)(c|cd|d)?$/, "abcd"), run(/(abcd|abc|ab|a)(c|cd|d|)$/, "abcd"), run(/(ab|a|abc|)(bcd|cd|d)/, "xabcd"), run(/(?:|a|b)c/, "abc"), run(/(ab|cd|ab|abab)*x/, "abcdababx"));
log(run(/^(?:abcdefgh|abcdefghi|abcdefg)i?$/, "abcdefghi"), run(/^(?:abcdefghijklmnopqrstuvwxyz|abcdefghijklmnopqrstuvwxy)z?!/, "abcdefghijklmnopqrstuvwxyz!"), run(/(?<=foo|barbaz)x/, "barbazx"));
log(run(/(\u4e2d\u6587|\u4e2d|\u0131n|in)n?/g, "xx\u4e2d\u6587"), run(/(\u4e2d\u6587|in)/, "plain in"), run(/(?:\u{1F600}|a|ab)b/u, "a\u{1F600}b"), run(/(?:for|foreach|format)(?=e)|zz/, "a format foreach"));
// words made at random from few letters, so that many are beginnings of others, then something that can fail
var bad = 0, sum = 0;
for (var n = 0; n < 220; n++) {
    var w = [], k = 2 + rnd(12), wide = rnd(3) === 0;
    while (w.length < k) { var s = "", l = rnd(rnd(4) === 0 ? 14 : 5); while (l-- > 0) s += (wide ? "ab\u0142" : "abc")[rnd(3)]; w.push(s); }
    var tail = ["", "$", "b", "(?:a|cc)$", "\\b", "(?=a)", "c*$"][rnd(7)], head = ["", "^", "(?:b|ab)", "x*"][rnd(4)];
    var re = new RegExp(head + "(" + w.join("|") + ")" + tail, ["", "g", "y", "u", "i"][rnd(5)]);
    var slow = new RegExp(head + "(" + w.map(x => x === "" ? "" : x.replace(/./gu, "[$&]")).join("|") + ")" + tail, re.flags);   // classes: not words
    for (var i = 0; i < 60; i++) {
        var t = "", l = rnd(12); while (l-- > 0) t += (rnd(5) === 0 && wide ? "\u0142" : "abc"[rnd(3)]);
        var a, b; for (var q = 0; q < 6; q++) { re.lastIndex = slow.lastIndex = 0; a = re.exec(t); b = slow.exec(t); }
        a = a && a.index + JSON.stringify(a); b = b && b.index + JSON.stringify(b);
        if (a !== b) { if (bad++ < 5) log("differs", re, JSON.stringify(t), a, b); }
        sum = (sum + h(String(a))) | 0;
    }
}
log(bad, sum);
