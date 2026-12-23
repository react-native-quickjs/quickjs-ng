/* A lookup of an int key takes a path of its own. It must agree with the general one about which keys are the same: a double with the value of an int is that
   int, a big integer or a string with its digits is another key; all of these can lie in one chain of the table. */
import { assert } from "./assert.js";

const half = (v) => v / 2; // a double, also where the value is whole
const n = 700;
const m = new Map(), s = new Set();
for (let i = -n; i < n; i++) {
    if (i % 3 === 0)
        m.set(half(i * 2), "d" + i);
    else
        m.set(i, "i" + i);
    m.set(BigInt(i), "b" + i);
    m.set(String(i), "s" + i);
    m.set(i + 0.5, "h" + i);
    s.add(half(i * 2));
}
assert(m.size, 8 * n);
for (let round = 0; round < 2; round++) {
    for (let i = -n; i < n; i++) {
        const own = (i % 3 === 0 ? "d" : "i") + i;
        assert(m.get(i), own);
        assert(m.get(half(i * 2)), own);
        assert(m.get(BigInt(i)), "b" + i);
        assert(m.get(String(i)), "s" + i);
        assert(m.get(i + 0.5), "h" + i);
        assert(s.has(i), true);
    }
    for (const k of [n, -n - 1, 1 << 30, -0x80000000, 0x7fffffff]) {
        assert(m.get(k), undefined);
        assert(m.has(k), false);
        assert(s.has(k), false);
    }
}
// -0 is 0; the ends of the int range, and just outside of it
const e = new Map([[-0, "zero"], [0x7fffffff, "max"], [-0x80000000, "min"], [0x80000000, "above"], [NaN, "nan"]]);
assert(e.get(0), "zero");
assert(e.get(-0), "zero");
assert(e.get(half(0xfffffffe)), "max");
assert(e.get(-0x80000000), "min");
assert(e.get(0x7fffffff + 1), "above");
assert(e.get(NaN), "nan");
// deleted by one form, looked up by the other
for (let i = 0; i < n; i++) {
    assert(m.delete(i & 1 ? i : half(i * 2)), true);
    assert(m.get(i), undefined);
    assert(m.get(BigInt(i)), "b" + i);
}
assert(m.size, 7 * n);
m.clear();
assert(m.get(-3), undefined);
