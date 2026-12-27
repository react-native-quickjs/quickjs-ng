import { assert } from "./assert.js";

for (const flags of ["ug", "uy", "vg"]) {
    for (const [source, length] of [["^.", 2], ["^", 0], ["(?:^).", 2], [".", 2], ["\\u{10000}", 2], ["[\\u{10000}a]", 2], ["\\ud800\\udc00", 2], ["(\\u{10000})b?", 2]]) {
        const regexp = new RegExp(source, flags);
        for (let i = 0; i < 3; i++) {
            regexp.lastIndex = 1;
            const match = regexp.exec("\ud800\udc00");
            assert(match.index, 0, source);
            assert(match[0].length, length, source);
            assert(regexp.lastIndex, length, source);
        }
    }
}
const second = /^./ug;
second.lastIndex = 2;
assert(second.exec("\ud800\udc00a"), null);
