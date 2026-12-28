// replace, replaceAll, split and match against the same done character by character
function assert(a, b, what) { if (a !== b) throw new Error(what + ": " + JSON.stringify(a) + " instead of " + JSON.stringify(b)); }
let seed = 12345;
const rnd = (n) => (seed = (seed * 1103515245 + 12345) & 0x7fffffff) % n;
const text = (n, abc) => { let s = ""; for (let i = 0; i < n; i++) s += abc[rnd(abc.length)]; return s; };
const at = (s, w, from) => { for (let i = from; i + w.length <= s.length; i++) { let j = 0; while (j < w.length && s.charCodeAt(i + j) === w.charCodeAt(j)) j++; if (j === w.length) return i; } return -1; };
function slowReplace(s, w, by, all) {
    let r = "", from = 0, p;
    while ((p = at(s, w, from)) >= 0) { r += s.substring(from, p) + by; from = p + w.length; if (!all || w.length === 0) break; }
    return r + s.substring(from);
}
const abcs = ["ab", "abc ", "a-b_c d1", "ab\u00e9\u00ff", "ab\u0100\u4e00", "a\ud83d\ude00b"];
for (let k = 0; k < 6000; k++) {
    const abc = abcs[k % abcs.length], s = text(rnd(k % 50 === 0 ? 700 : 40), abc), w = text(1 + rnd(3), abc), by = text(rnd(4), abcs[rnd(abcs.length)]);
    assert(s.replace(w, by), slowReplace(s, w, by, false), "replace");
    assert(s.replaceAll(w, by), slowReplace(s, w, by, true), "replaceAll");
    assert(s.replaceAll(w, by).length, s.length + (s.split(w).length - 1) * (by.length - w.length), "its length");
}
assert("abcabc".replace("b", "[$&$`$']"), "a[bacabc]cabc", "a pattern in the replacement"); assert("abcabc".replaceAll("b", "$$"), "a$ca$c", "dollars");
assert("abc".replace("", "x"), "xabc", "nothing replaced"); assert("abc".replaceAll("", "x"), "xaxbxcx", "nothing replaced everywhere"); assert("abc".replaceAll("abc", ""), "", "all gone");
assert("ab".replaceAll("a", ""), "b", "one left"); assert(("a".repeat(1000)).replaceAll("a", "bc"), "bc".repeat(1000), "many"); assert("xay".replace("a", (m, p, s) => m + p + s), "xa1xayy", "a function");
assert("undefined".replace(undefined, null), "null", "converted"); assert((123).toString().replace(2, 5), "153", "numbers");
{   const big = "0123456789".repeat(200).slice(5), r = big.slice(3, 1500).replace("9", "#"); assert(r.length, 1497, "a slice"); assert(r[1], "#", "a slice's place"); }
{   let o = {}; o["x-y".replace("-", "")] = 1; assert(o.xy, 1, "as a name"); assert("ab".replace("b", "") === "a", true, "one character"); }

const words = (s, inWord) => { const r = []; let from = -1; for (let i = 0; i <= s.length; i++) { const is = i < s.length && inWord(s[i]); if (is && from < 0) from = i; if (!is && from >= 0) { r.push([from, i]); from = -1; } } return r; };
const isWord = (c) => c >= "a" && c <= "z" || c >= "0" && c <= "9" || c === "_", isSpace = (c) => c === " ";
const same = (a, b, what) => { assert(a === null ? "null" : a.join("|"), b === null ? "null" : b.join("|"), what); if (a) assert(a.length, b.length, what + ", how many"); };
const m1 = (s) => s.match(/\w+/g), s1 = (s) => s.split(/\s+/), s2 = (s, n) => s.split(/(\s)(-)?/, n), r1 = (s) => s.replace(/\w+/g, "<$&>"), r2 = (s) => s.replace(/\w+/g, (m, p) => p + m);
for (let k = 0; k < 6000; k++) {
    const s = text(rnd(k % 100 === 0 ? 900 : 50), k & 1 ? "ab1_  -." : k & 2 ? "ab \u0100." : "abcdefgh ,;:!?/()[]"), w = words(s, isWord), g = words(s, isSpace);
    same(m1(s), w.length ? w.map(([a, b]) => s.substring(a, b)) : null, "match");
    { const parts = []; let p = 0; for (const [a, b] of g) { parts.push(s.substring(p, a)); p = b; } parts.push(s.substring(p)); same(s1(s), parts, "split"); }
    { const parts = []; let p = 0; for (let i = 0; i < s.length; i++) if (s[i] === " ") { const dash = s[i + 1] === "-"; parts.push(s.substring(p, i), " ", dash ? "-" : undefined); if (dash) i++; p = i + 1; } parts.push(s.substring(p)); same(s2(s), parts, "split with groups"); same(s2(s, 4), parts.slice(0, 4), "a limit"); assert(s2(s, 0).length, 0, "no parts"); }
    { let r = "", q = "", p = 0; for (const [a, b] of w) { r += s.substring(p, a) + "<" + s.substring(a, b) + ">"; q += s.substring(p, a) + a + s.substring(a, b); p = b; } assert(r1(s), r + s.substring(p), "replace with g"); assert(r2(s), q + s.substring(p), "with a function"); }
}
{   "one two".match(/\w+/g); assert(RegExp.lastMatch, "two", "the last match"); "a1b22c".split(/\d+/); assert(RegExp.lastMatch, "22", "of split"); assert("".split(/a/).length, 1, "of nothing"); assert("".split(/a*/).length, 0, "of nothing, matched"); }
{   const parts = "a b".split(/ /); parts.push("c"); parts[1] = 5; parts.length = 2; assert(parts.join(), "a,5", "an ordinary array"); assert(Object.getPrototypeOf(parts), Array.prototype, "its prototype"); }
