// The ranges of a class in any order, nested, overlapping and adjacent, match what each one alone does.
import { assert } from "./assert.js";

const chars = "abcdefghijklmnopqrstuvwxyz";
let seed = 7;
const rnd = (n) => (seed = (seed * 1103515245 + 12345) & 0x7fffffff) % n;

for (let r = 0; r < 400; r++) {
    const ranges = [];
    for (let i = rnd(7) + 1; i > 0; i--) {
        const a = rnd(26), b = a + rnd(26 - a);
        ranges.push([a, b]);
    }
    const source = ranges.map(([a, b]) => a === b ? chars[a] : chars[a] + "-" + chars[b]).join("");
    const want = [...chars].filter((c, i) => ranges.some(([a, b]) => i >= a && i <= b)).join("");
    assert(chars.replace(new RegExp(`[^${source}]`, "g"), ""), want, source);
    assert(chars.replace(new RegExp(`[${source}]`, "g"), "").length, 26 - want.length, source);
}
assert(/[\u{10fffe}-\u{10ffff}a-c\u{10ffff}b-d]/u.test("\u{10ffff}"), true);
