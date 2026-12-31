// Typed arrays and small buffers that were just made, and what happens to them when a buffer goes, moves or is kept by one of its views.
function check(got, want, what) { if (got !== want) throw Error(what + ': ' + got + ', not ' + want); }
function churn() { let k = []; for (let i = 0; i < 3000; i++) k = [i, { i }, new Uint8Array(8)]; return k; }

// a view keeps its buffer, also a buffer with the bytes inside
const kept = [];
for (let i = 0; i < 5000; i++) {
    const u = new Uint8Array(i % 200);
    u.fill(i & 255);
    if (i % 7 === 0) kept.push([i, u.subarray(1), u.buffer.byteLength]);
    if (i % 1000 === 0) churn();
}
churn();
for (const [i, v, n] of kept) {
    check(n, i % 200, 'length of a buffer');
    check(v.buffer.byteLength, n, 'length of the buffer of a view');
    check(v.length, Math.max(n - 1, 0), 'length of a view');
    for (let j = 0; j < v.length; j++) if (v[j] !== (i & 255)) throw Error('byte ' + j + ' of ' + i);
}

// new views are empty when their buffer gives its memory away, old ones too
for (const size of [0, 8, 64, 128, 129, 4096]) {
    for (let round = 0; round < 50; round++) {
        const b = new ArrayBuffer(size), old = new Uint8Array(b), dv = new DataView(b);
        old.fill(round);
        if (round % 10 === 0) churn();
        const views = [new Uint8Array(b), new Uint16Array(b, 0, size >> 2), old.subarray(0, 4)], other = new Uint8Array(new ArrayBuffer(size));
        const c = b.transfer();
        check(b.detached, true, 'detached');
        check(b.byteLength, 0, 'length after transfer');
        check(c.byteLength, size, 'length of what got the memory');
        for (const v of [old, ...views]) { check(v.length, 0, 'view after transfer'); check(v[0], undefined, 'element after transfer'); }
        let threw = false;
        try { dv.getUint8(0); } catch (e) { threw = e instanceof TypeError; }
        check(threw, true, 'DataView after transfer');
        check(other.length, size, 'a view of another buffer');
        const w = new Uint8Array(c);
        for (let j = 0; j < size; j++) if (w[j] !== round) throw Error('byte after transfer');
        const d = c.transfer(size + 16), e = new Uint8Array(d);
        check(w.length, 0, 'view after a longer transfer');
        check(e.length, size + 16, 'length after a longer transfer');
        check(e[size + 3], 0, 'new bytes');
        if (size) check(e[size - 1], round, 'old bytes');
    }
}

// a buffer that changes its length
for (let round = 0; round < 50; round++) {
    const b = new ArrayBuffer(8, { maxByteLength: 64 });
    const all = new Uint8Array(b), fixed = new Uint8Array(b, 0, 8), part = new Uint8Array(b, 4, 2);
    b.resize(32);
    check(all.length, 32, 'follows'); check(fixed.length, 8, 'does not follow');
    const late = new Uint8Array(b, 16, 16);
    b.resize(6);
    check(all.length, 6, 'follows'); check(fixed.length, 0, 'out of bounds'); check(part.length, 2, 'inside'); check(late.length, 0, 'behind the end');
    b.resize(64);
    check(fixed.length, 8, 'inside again'); check(late.length, 16, 'inside again');
}

// they are objects like others
class Sub extends Uint8Array { constructor(a, b, c) { super(a, b, c); } }
const pool = new ArrayBuffer(4096), map = new WeakMap(), subs = [];
for (let i = 0; i < 4000; i++) {
    const s = new Sub(pool, i & 1023, 16);
    s.tag = { i };
    if (i % 5 === 0) { map.set(s, i); subs.push(s); }
    if (i % 11 === 0) Object.setPrototypeOf(s, null);
}
churn();
subs.forEach((s, k) => {
    check(s.tag.i, k * 5, 'property'); check(map.get(s), k * 5, 'WeakMap');
    check(Object.getPrototypeOf(s), k * 5 % 11 === 0 ? null : Sub.prototype, 'prototype');
});
new Uint8Array(pool).fill(9);
for (const s of subs) if (s[15] !== 9) throw Error('shared bytes');

// slice copies, of a subclass by its constructor
const src = Uint8Array.from({ length: 200 }, (_, i) => i), s1 = src.slice(10, 20), s2 = src.slice(5);
check(s1.join(), '10,11,12,13,14,15,16,17,18,19', 'slice'); check(s2.length, 195, 'slice'); check(s1.buffer.byteLength, 10, 'slice');
check(new Sub(src).slice(1, 3) instanceof Sub, true, 'slice of a subclass');
const f = new Float64Array(5).fill(1.5);
check(f.slice(1, 4).join(), '1.5,1.5,1.5', 'slice of numbers');
check(new BigInt64Array(3).slice(1).length, 2, 'slice of bigints');

// a copy of the structured kind takes the memory
if (typeof structuredClone === 'function') {
    for (const size of [16, 128, 1000]) {
        const b = new ArrayBuffer(size), v = new Uint8Array(b).fill(5), t = structuredClone({ b, v }, { transfer: [b] });
        check(v.length, 0, 'view after a clone'); check(t.v.buffer, t.b, 'the clone'); check(t.v[size - 1], 5, 'bytes of the clone');
        check(structuredClone(t.v)[3], 5, 'a clone of a view');
    }
}
(typeof print === "function" ? print : console.log)('ok');
