import { assert } from "./assert.js";

// Sticky regexps that are tried in turn at one position, as a tokenizer does. A pattern that cannot start with the next character gives null and
// lastIndex 0 without a run of the matcher; every pattern, flag and text gives what the matcher gives.
const out = [];
const patterns = [
    /[a-z]+/y, /[a-z]+/iy, /[a-z]+/uy, /[a-z]+/iuy, /\d*/y, /(?:)/y, /(?=a)/y, /(?!a)/y, /(?!a)\w/y, /(?<=a)b/y, /(?<!a)b/y, /^b/y, /^b/my, /$/y, /\bb/y,
    /b$/my, /\s+/y, /\S/y, /./y, /./sy, /[^]/y, /\u212a/iy, /\u212a/iuy, /k/iy, /k/iuy, /\u017f/iy, /s/iuy, /\xe9/iy, /\xc9/iuy, /\xff/iy, /\u0178/iy, /\xb5/iy,
    /[^a-z]/y, /[^a-z]/iuy, /(a)?b/y, /(?:a|bc|)c/y, /(\w)\1/y, /(\w)?\1b/y, /[\p{L}]/uy, /\p{Lu}/uy, /[\u{1f600}]/uy, /(?:x{0,2})b/y, /(?:x{2})b/y,
    /[\p{L}--[a-z]]/vy, /[[a-z]&&[b-d]]/vy, /\r?\n|[\r\u2028\u2029]/y, /\/\*(?:[^*]|\*(?!\/))*(\*\/)?/y, /[]/y, /a|[]/y, /\x00/y, /(?<n>b)/y, /b/dy, /b/gy,
];
const texts = ["", "a", "b", "ab", "abc", "aab\nb", "K\u212ak", "s\u017fS", "\xe9\xc9\xff\xb5", "xb xxb", " \t\r\n\u2028", "/* a */ b", "\u{1f600}b", "\xe9b\0b", "bb1"];
for (const re of patterns)
    for (const s of texts)
        for (let at = 0; at <= s.length + 1; at++) {
            re.lastIndex = at;
            const m = re.exec(s);
            out.push(m === null ? "-" + re.lastIndex : m.index + "," + [...m].map(String) + "," + re.lastIndex);
        }
let h = 0;
for (const c of out.join(";"))
    h = (h * 31 + c.codePointAt(0)) | 0;
assert(out.length, 4346);
assert(h, -1112762928);

// what the call reads and writes besides
const word = /[a-z]+/y;
for (const [at, want] of [[-3, "ab"], [1.5, "b"], [NaN, "ab"], ["1", "b"], [2 ** 31, null], [2 ** 32, null], [{ valueOf() { return 1; } }, "b"]]) {
    word.lastIndex = at;
    const m = word.exec("ab");
    assert(m === null ? null : m[0], want);
    assert(word.lastIndex, m === null ? 0 : 2);
}
let read = 0;
assert(word.exec({ toString() { read++; return "9"; } }), null);
assert(word.exec(9), null);
assert(read, 1);

/(x)y/.exec("xy");
word.lastIndex = 0;
assert(word.exec("9"), null);
assert(RegExp.$1, "x");      // a failed match leaves the statics

const fixed = Object.freeze(/a/y);
let thrown = "";
try { fixed.exec("b"); } catch (e) { thrown = e.name; }
assert(thrown, "TypeError"); // lastIndex cannot be written

const changed = /a/y;
assert(changed.exec("b"), null);
changed.compile("b", "y");
assert(changed.exec("b")[0], "b");
changed.compile("b", "");
changed.lastIndex = 7;
assert(changed.exec("ab").index, 1);
assert(changed.lastIndex, 7);
class Sub extends RegExp { }
const sub = new Sub("a", "y");
assert(sub.exec("b"), null);
assert(sub.exec("a")[0], "a");
