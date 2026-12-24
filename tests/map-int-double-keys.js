/* A number finds its entry in a Map or Set whichever form it is held in, an int or a double, also after the table has grown. */
import { assert } from "./assert.js";

const half = [0.5];
const dbl = (v) => (v + half[0]) - half[0]; /* the same number, computed as a double */
const ints = [0, 1, -1, 2, 7, 1024, 65536, -65536, 1 << 30, 2147483647, -2147483648];
const others = [2147483648, -2147483649, 4294967296, 1e300, -1e300, 0.5, -0.5, 1.5, Infinity, -Infinity, 2 ** 53, 5e-324];

for (const grow of [0, 5000]) {
    const m = new Map(), s = new Set();
    for (const v of ints) { m.set(v, "i" + v); s.add(v); }
    for (const v of others) { m.set(v, "o" + v); s.add(v); }
    m.set(NaN, "nan"); s.add(NaN);
    for (let i = 0; i < grow; i++) { m.set(3 * 4096 * i + 3, i); s.add(3 * 4096 * i + 3); }
    for (const v of ints) {
        assert(m.get(dbl(v)), "i" + v);
        assert(m.get(v), "i" + v);
        assert(s.has(dbl(v)) && s.has(v));
        assert(m.get(BigInt(v)), undefined);
        assert(m.get(String(v)), undefined);
    }
    for (const v of others) { assert(m.get(v), "o" + v); assert(s.has(v)); }
    assert(m.get(-0), "i0");
    assert(m.get(0 / 0), "nan");
    assert(m.get(3.25), undefined);
    for (let i = 0; i < grow; i += 7) assert(m.get(dbl(3 * 4096 * i + 3)), i);
    const size = m.size;
    for (const v of ints) { m.set(dbl(v), "again"); assert(m.get(v), "again"); }
    assert(m.size, size);
    for (const v of ints) { assert(m.delete(dbl(v))); assert(!m.has(v)); }
    assert(m.size, size - ints.length);
}

/* stored as a double, found by an int, and a bigint of the same value beside it */
const m = new Map([[dbl(12), "d"], [12n, "big"], ["12", "str"]]);
assert(m.get(12), "d");
assert(m.get(12n), "big");
assert(m.get("12"), "str");
assert([...m.keys()].map((k) => typeof k).join(), "number,bigint,string");
