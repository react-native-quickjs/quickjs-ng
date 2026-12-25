// Regexp calls that end at the first character: sticky ones at lastIndex, and ones that begin with ^. And calls close to them that must not end there.
var log = typeof console !== "undefined" ? console.log : print;
var words = /[a-z]+/y, digits = /[0-9]+/y, start = /^[xy]z?/, maybe = /[0-9]*/y, both = /^q/y, glob = /^q/g, wide = /[\u0400-\u04ff]+/y;
var noCase = /k+/iy, uni = /[a-z]/uy, many = /(a)(b)?(c)?(d)?(e)?(f)?/y;

function ex(re, s, at) { re.lastIndex = at; var m = re.exec(s); return m === null ? "null@" + re.lastIndex : m[0] + "@" + re.lastIndex + "#" + m.index; }
function te(re, s, at) { re.lastIndex = at; return re.test(s) + "@" + re.lastIndex; }
function first(s) { return start.exec(s) === null ? 0 : 1; }
function firstTest(s) { return start.test(s) ? 1 : 0; }

function lex(s) {
    var at = 0, out = "", m;
    while (at < s.length) {
        words.lastIndex = digits.lastIndex = wide.lastIndex = at;
        if (words.test(s)) { out += "w" + words.lastIndex; at = words.lastIndex; }
        else if ((m = digits.exec(s)) !== null) { out += "d" + m[0]; at = digits.lastIndex; }
        else if (wide.test(s)) { out += "c"; at = wide.lastIndex; }
        else { out += "."; at++; }
        if (words.lastIndex !== at && words.lastIndex !== 0) out += "!";
    }
    return out;
}

var texts = ["abc 123 de4", "", " ", "xz", "q", "K", "\u212a", "\u0416\u0417 ab", "a\u0416", "9", "abcdef"];
var res = [words, digits, maybe, both, glob, wide, noCase, uni, many];
function round(n) {
    var h = [], i, j;
    for (i = 0; i < res.length; i++)
        for (j = 0; j < texts.length; j++)
            h.push(ex(res[i], texts[j], n % 5), te(res[i], texts[j], n % 5));
    return h.join();
}
var seen = {}, i, r;
for (i = 0; i < 400; i++) {
    r = round(i);
    if (seen[i % 5] === undefined) { seen[i % 5] = r; log(r); }
    else if (seen[i % 5] !== r) { log("changed", i, r); break; }
}
for (i = 0, r = 0; i < 3000; i++) r += first(texts[i % 11]) + 2 * firstTest(texts[i % 11]);
log(r, lex(texts[0]), lex(texts[7]));
for (i = 0; i < 500; i++) lex(texts[i % 11]);

// lastIndex: beyond the end, negative, not a number, an object, not writable
log(ex(words, "abc", 3), ex(words, "abc", 4), ex(words, "abc", 1e10), ex(words, "abc", -1), ex(words, " bc", -1), ex(words, " bc", 1.5), ex(words, "abc", "1"));
log(ex(words, " bc", { valueOf() { log("read"); return 0; } }), te(words, "abc", NaN));
start.lastIndex = 7; log(first("a"), start.lastIndex, firstTest("a"), start.lastIndex, first("x"), start.lastIndex);
start.lastIndex = { valueOf() { log("read by ^"); return 0; } }; log(first("a"), firstTest("a")); start.lastIndex = 0;
var fixed = Object.freeze(/z/y);
for (i = 0; i < 2; i++) try { log(fixed.exec("a")); } catch (e) { log(e.name); }

// what a failed match leaves in the statics
words.lastIndex = 0; words.exec("before 1"); ex(digits, "x", 0); log(RegExp.lastMatch, RegExp.$1 === "", RegExp["$'"]);
many.lastIndex = 0; many.exec("abcdef!"); log(RegExp.$1 + RegExp.$2 + RegExp.$3 + RegExp.$4 + RegExp.$5 + RegExp.$6 + "|" + RegExp.$7, RegExp.lastParen);
words.lastIndex = 0; words.exec("next"); log([RegExp.$1, RegExp.$2, RegExp.$5, RegExp.$9].join("|"), RegExp.lastParen === "");
/(n)(o)(t)/.exec("not"); log(RegExp.$1, RegExp.$2, RegExp.$3, "[" + RegExp.$4 + "]"); /(n)(o)(t)(e)/.exec("note"); log(RegExp.$3, RegExp.$4, "[" + RegExp.$5 + "]");

// a text that is no string, a receiver that is no regexp
log(te(digits, 5, 0), te(words, null, 0), te(words, undefined, 0), te(words, "a" + texts[0], 1));
try { words.exec.call({}, "a"); } catch (e) { log(e.name); }

// replaced on one regexp, then for all of them
digits.exec = function (s) { log("own exec"); return null; }; log(te(digits, "a", 0)); delete digits.exec; log(te(digits, "a", 0));
var old = RegExp.prototype.exec, calls = 0;
RegExp.prototype.exec = function (s) { calls++; return old.call(this, s); };
log(te(words, "1", 0), firstTest("a"), first("a"), calls);
RegExp.prototype.exec = function (s) { return []; };
log(te(words, "1", 0), firstTest("a"));
RegExp.prototype.exec = old;
log(te(words, "1", 0), firstTest("a"), lex(texts[0]));
RegExp.prototype.test = function () { return "mine"; };
log(firstTest("a"), start.test("a"));
