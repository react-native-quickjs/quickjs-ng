/* A long string that was joined from others is the same key as its text in
   one piece, however it was joined. */
import { assert } from "./assert.js";

const a = "abcdefghij".repeat(1000), b = "klmnopqrst".repeat(1000), wide = "\u4e2d".repeat(9000);
const flat = (s) => JSON.parse(JSON.stringify(s));

for (const [left, right] of [[a, b], [a, wide], [wide, b]]) {
    const map = new Map(), joined = new Map(), set = new Set();
    for (let i = 0; i < 50; i++) {
        map.set(flat(left + i + right), i);
        joined.set((left + i) + right, i);
    }
    for (let i = 0; i < 50; i++) {
        assert(map.get((left + i) + right), i);
        assert(map.get(left + (i + right)), i);
        assert(joined.get(flat(left + i + right)), i);
        assert(joined.has(left + (i + right)), true);
        set.add((left + i) + right).add(left + (i + right)).add(flat(left + i + right));
    }
    assert(set.size, 50);
    assert(Map.groupBy([1, 2], (i) => i === 1 ? left + right : flat(left + right)).size, 1);
    for (let i = 0; i < 50; i++)
        assert(map.delete((left + i) + right), true);
    assert(map.size, 0);
}
