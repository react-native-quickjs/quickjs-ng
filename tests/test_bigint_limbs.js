import { assert } from "./assert.js";

// BigInt arithmetic around the edges of one and two machine words, checked against identities and against decimal and binary text.
let seed = 0x9e3779b9;
function r32() { seed ^= seed << 13; seed ^= seed >>> 17; seed ^= seed << 5; return seed >>> 0; }
const edge = [];
for (const p of [0n, 1n, 31n, 32n, 62n, 63n, 64n, 65n, 127n, 128n, 192n, 256n]) for (const d of [-2n, -1n, 0n, 1n, 2n]) edge.push(2n ** p + d, -(2n ** p) + d);
function big() {
    if (r32() % 3 === 0) return edge[r32() % edge.length];
    let v = 0n;
    for (let n = 1 + r32() % 12; n > 0; n--) v = (v << 32n) | BigInt(r32() & 1 ? r32() : 0xffffffff);
    return r32() & 1 ? -v : v;
}
const abs = x => x < 0n ? -x : x;
function fromText(t) { let v = 0n; for (const c of t.replace("-", "")) v = v * 10n + BigInt(c.charCodeAt(0) - 48); return t[0] === "-" ? -v : v; }
function check(a, b) {
    assert(a - b + b, a);
    assert((a + b) * (a - b), a * a - b * b);
    if (b !== 0n) {
        const q = a / b, r = a % b;
        assert(q * b + r, a);
        assert(abs(r) < abs(b) && (r === 0n || (r < 0n) === (a < 0n)));
    }
    assert((a & b) + (a | b), a + b);
    assert((a ^ b) + 2n * (a & b), a + b);
    assert(~a, -a - 1n);
    assert(a < b, a - b < 0n);
    assert(a === b, a - b === 0n);
    assert(a >= b, !(b > a));
    let c = a; c++; assert(c, a + 1n); c--; c--; assert(c, a - 1n);
    for (const k of [0n, 1n, 31n, 32n, 63n, 64n, 65n, 130n]) {
        assert(a << k, a * 2n ** k);
        assert((a >> k) * 2n ** k + (a & (2n ** k - 1n)), a);
        assert(BigInt.asUintN(Number(k), a), a & (2n ** k - 1n));
        if (k > 0n) { const u = BigInt.asUintN(Number(k), a); assert(BigInt.asIntN(Number(k), a), u >= 2n ** (k - 1n) ? u - 2n ** k : u); }
    }
    assert(fromText(a.toString()), a);
    assert(BigInt(a.toString()), a);
    assert(BigInt("0x" + abs(a).toString(16)), abs(a));
    assert(BigInt("0b" + abs(a).toString(2)), abs(a));
    const d = Number(a);
    assert(d, Number(a.toString()));
    assert(a < d, a < BigInt(d));
    assert(a == d, a === BigInt(d));
}
for (const a of edge) for (const b of [0n, 1n, -1n, 10n, 2n ** 63n, -(2n ** 63n), 2n ** 64n - 1n]) check(a, b);
for (let i = 0; i < 3000; i++) check(big(), big());
assert((10n ** 40n).toString(), "1" + "0".repeat(40));
assert((-(2n ** 63n)).toString(), "-9223372036854775808");
assert((2n ** 64n - 1n).toString(36), "3w5e11264sgsf");
assert((-(2n ** 63n)) / -1n, 9223372036854775808n);
assert((-2n) ** 63n, -9223372036854775808n);
assert(2n ** 63n, 9223372036854775808n);
const s = new BigInt64Array(1), u = new BigUint64Array(1);
for (const a of edge) { s[0] = a; u[0] = a; assert(s[0], BigInt.asIntN(64, a)); assert(u[0], BigInt.asUintN(64, a)); assert(s.indexOf(a), s[0] === a ? 0 : -1); assert(u.includes(a), u[0] === a); }
const m = new Map(edge.map(e => [e, String(e)]));
for (const e of edge) assert(m.get(e + 1n - 1n), String(e));
