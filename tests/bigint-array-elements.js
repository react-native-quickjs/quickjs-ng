import { assert } from "./assert.js";

/* Elements of arrays of 64-bit integers, read and written by index. */
function sum(a, n) {
    let s = 0n;
    for (let i = 0; i < n; i++) {
        a[i] = BigInt(i) - 3n;
        s += a[i];
    }
    return s;
}
const s64 = new BigInt64Array(100), u64 = new BigUint64Array(100);
for (let r = 0; r < 100; r++) {
    assert(sum(s64, 100), 4650n);
    assert(sum(u64, 100), 4650n + 3n * 2n ** 64n);
}
assert(s64[0], -3n);
assert(u64[0], 2n ** 64n - 3n);
s64[1] = 2n ** 63n;
assert(s64[1], -(2n ** 63n));
assert(s64[100], undefined);
s64[100] = 1n;
assert(100 in s64, false);
let caught = 0;
for (const v of [1, undefined, "x"]) {
    try {
        s64[2] = v;
    } catch (e) {
        caught++;
        assert(e instanceof (v === "x" ? SyntaxError : TypeError));
    }
}
assert(caught, 3);
s64[3] = "12";
assert(s64[3], 12n);
assert(Reflect.set(s64, 4, true) && s64[4], 1n);
