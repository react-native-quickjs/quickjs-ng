// `replace`, global `match` and `split` with untouched regexps take short ways; the results and RegExp's legacy statics are as in the long ones.
var log = [];
function st() { return [RegExp.lastMatch, RegExp.leftContext.length, RegExp.rightContext.length, RegExp.$1, RegExp.lastParen, RegExp.input.length].join("|"); }
function say(...a) { log.push(a.join(",")); }
var big = "abcabab".repeat(3000), huge = "xyab".repeat(20000), wide = "ab\u4e00ab\u4e01ab";
for (var i = 0; i < 40; i++) {
    log.length = 0;
    say("aabaab".replace(/ab/g, "-"), st());
    say("aaaa".replace(/aa/g, "b"), "aaaaa".replace(/aa/g, ""), st());
    say(big.replace(/ab/g, "").length, big.replace(/ab/g, "xyz").length, st());
    say(huge.replace(/ab/g, "q").length, huge.match(/xy/g).length, st());
    say(wide.replace(/ab/g, "\u4e02").length, wide.match(/ab/g).length, wide.replace(/\u4e00/g, "k"), st());
    say("none".replace(/zz/g, "y"), "abc".match(/zz/g), st());
    say("a.b.c".replace(/\./g, "/"), "a.b.c".split(/\./).length, st());
    say("aabaa".replace(/a/gy, "x"), "baa".replace(/a/gy, "x"), "aab".replace(/a/y, "x"), st());
    say("[" + "  trim me ".replace(/^\s*(\S*(\s+\S+)*)\s*$/, "$1") + "]", st());
    say("[" + "xx".replace(/^(a)?xx$/, "$1") + "]", "[" + "xx".replace(/^xx(y)?$/, "$2") + "]", "xx".replace(/^xx$/, "$1"), "xx".replace(/^x(x)$/, "$0"), st());
    say("word".replace(/^\s*|\s*$/g, ""), " word ".replace(/^\s*|\s*$/g, ""), "word".replace(/^\s*|\s*$/g, "+"), "".replace(/^\s*|\s*$/g, ""), st());
    say("abc".replace(/b/, "$&$&$`$'$$"), "abc".replace(/(b)(c)/, "$2$1"), "abc".replace(/(?<n>b)/, "<$<n>>"), st());
    say("x1y22".replace(/\d+/g, (m, p) => m.length + ":" + p), "a-b".replaceAll(/-/g, "+"), st());
    say("aXbx".replace(/x/gi, "_"), "\u00e9a\u00e9".replace(/\u00e9/g, "e"), "a\ud83d\ude00b".replace(/(?:)/gu, "-").length, st());
    var r = /b/g; r.lastIndex = 2; say("abcb".replace(r, "*"), r.lastIndex); r.lastIndex = 5; say("zzz".replace(r, "*"), r.lastIndex);
    r = /b/; r.lastIndex = 2; say("abcb".replace(r, "*"), r.lastIndex); r = /b/y; r.lastIndex = 1; say("abcb".replace(r, "*"), r.lastIndex);
    try { "a".replaceAll(/a/, "b"); say("no error"); } catch (e) { say(e instanceof TypeError); }
    say(/a/g[Symbol.replace]("banana", "o"), "banana".replace(/a/g, { toString() { return "t"; } }), "banana".replace(/a/g, 5), st());
    r = /a/g; r.extra = 1; say("banana".replace(r, "q"));
    r = /a/g; r[Symbol.replace] = function () { return "own"; }; say("banana".replace(r, "q"));
}
var x = log.join("\n"), orig = RegExp.prototype[Symbol.replace], ex = RegExp.prototype.exec, n = 0;
RegExp.prototype[Symbol.replace] = function (s, t) { return "patched " + s + t; };
say("banana".replace(/a/g, "q"));
RegExp.prototype[Symbol.replace] = orig;
RegExp.prototype.exec = function (s) { n++; return ex.call(this, s); };
say("banana".replace(/a/g, "q"), n);
RegExp.prototype.exec = ex;
say("banana".replace(/a/g, "q"), n);
var h = 0, all = log.join("\n");
for (i = 0; i < all.length; i++) h = (h * 31 + all.charCodeAt(i)) | 0;
var out = typeof print === "function" ? print : console.log;
if (h !== 131746064) { out(all); throw Error("differs: " + h); }
out("ok");
// `exec` with more groups than a small array has, and with a plain text, many times
var many = /(a)(b)(c)(d)(e)(f)(g)(h)(i)?(j)/, most = /(((\w+):\/\/)([^\/:]*)(:(\d+))?)?([^#?]*)(\?([^#]*))?(#(.*))?/, kept = [];
for (i = 0; i < 5000; i++) {
    var m = many.exec("..abcdefghj" + i), u = most.exec("http://host" + i + ":80/p?q#f"), t = /=/.exec("a=b" + i), g2 = /=/g;
    if (m.length !== 11 || m[9] !== undefined || m[10] !== "j" || m.index !== 2 || m.input !== "..abcdefghj" + i || m.groups !== undefined || RegExp.$1 !== "") throw Error("many");
    if (u.join() !== `http://host${i}:80/p?q#f,http://host${i}:80,http://,http,host${i},:80,80,/p,?q,q,#f,f`) throw Error("most " + u);
    if (t[0] !== "=" || t.index !== 1 || t.length !== 1 || /=/.exec("none" + i) !== null || !/=/.test("x=") || /=/.test("x" + i)) throw Error("text");
    g2.lastIndex = 2; if (g2.exec("a=b=" + i).index !== 3 || g2.lastIndex !== 4 || g2.exec("a=b=" + i) !== null || g2.lastIndex !== 0) throw Error("text /g");
    if (i % 500 === 0) { m.extra = i; m.push(i); kept.push(m, u); }
}
for (i = 0; i < 10; i++) if (kept[2 * i].extra !== i * 500 || kept[2 * i][11] !== i * 500 || kept[2 * i + 1][4] !== "host" + i * 500) throw Error("kept");
