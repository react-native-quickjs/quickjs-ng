/* Typed arrays in order: every type, lengths on both sides of each way to sort, numbers with odd places in the order, and comparators that do things. */
const out = [], types = [Int8Array, Uint8Array, Uint8ClampedArray, Int16Array, Uint16Array, Int32Array, Uint32Array, Float32Array, Float64Array, BigInt64Array, BigUint64Array];
if (globalThis.Float16Array) types.push(Float16Array);
let seed = 1; const rnd = () => (seed = Math.imul(seed, 1103515245) + 12345 | 0) ^ seed >>> 15;
const odd = [NaN, -0, 0, Infinity, -Infinity, 1e-300, -1e-300, 5e-324, 1.5, -1.5, 1e300, 2 ** 40, 0.1];
let bad = [], sum = 0;
for (const T of types) {
    const big = T.name.startsWith('Big'), fl = T.name.startsWith('Float');
    const key = x => typeof x === 'bigint' ? String(x) : Object.is(x, -0) ? '-0' : String(x);
    for (const n of [0, 1, 2, 39, 40, 59, 60, 79, 80, 199, 200, 1000]) for (const kind of [0, 1, 2, 3]) {
        const a = T.from({ length: n }, (_, i) => { const r = kind === 0 ? rnd() : kind === 1 ? i : kind === 2 ? (rnd() & 3) : -i; return big ? BigInt(r) * 0x1234567n : fl && kind === 0 ? (i % 7 === 0 ? odd[i % 13] : r / 1000) : r; });
        const lt = (x, y) => x < y ? -1 : x > y ? 1 : x !== x ? (y !== y ? 0 : 1) : y !== y ? -1 : x === 0 && y === 0 ? Object.is(x, y) ? 0 : Object.is(x, -0) ? -1 : 1 : 0;
        const want = Array.from(a).sort(lt).map(key).join(), up = a.slice().sort(), viaCmp = a.slice().sort(lt), down = a.toSorted((x, y) => lt(y, x));
        if (Array.from(up, key).join() !== want) bad.push(T.name + n + 'k' + kind);
        if (Array.from(viaCmp, key).join() !== want) bad.push(T.name + n + 'c' + kind);
        if (Array.from(down, key).reverse().join() !== want) bad.push(T.name + n + 'd' + kind);
        if (!big && !(fl && kind === 0)) { if (a.slice().sort((x, y) => x - y).join() !== up.join() || a.slice().sort((x, y) => y - x).reverse().join() !== up.join()) bad.push(T.name + n + 's' + kind); }
        sum += n ? Number(up[n >> 1]) || 0 : 0;
    }
}
out.push(bad.length, bad.slice(0, 5).join(), sum);
/* equal ones keep their places; the comparator throws, returns odd things, and writes to the array */
const f = Float64Array.from({ length: 300 }, (_, i) => i % 10 + i / 1000); out.push(f.slice().sort((a, b) => Math.floor(a) - Math.floor(b)).slice(28, 33).join());
try { new Int32Array(100).sort(() => { throw new Error('no'); }); } catch (e) { out.push(e.message); }
try { new BigInt64Array(100).sort((a, b) => a - b); } catch (e) { out.push(e.name); }
out.push(Int32Array.of(3, 1, 2).sort((a, b) => ({ valueOf() { return a - b; } })).join(), Int32Array.of(3, 1, 2).sort(() => NaN).join());
const w = Int32Array.of(5, 4, 3, 2, 1); w.sort((a, b) => { w[0] = 99; return a - b; }); out.push(w.join());
if (ArrayBuffer.prototype.resize) { const rb = new ArrayBuffer(400, { maxByteLength: 800 }), r = new Int32Array(rb).map((_, i) => 100 - i), q = new Int32Array(rb); q.set(r); let once = 0; q.sort((a, b) => { if (!once++) rb.resize(200); return a - b; }); out.push(q.length, q[0], q[49]); }
if (typeof SharedArrayBuffer === 'function') { const sh = new Int32Array(new SharedArrayBuffer(800)); for (let i = 0; i < 200; i++) sh[i] = 200 - i; out.push(sh.sort()[0], sh[199]); }
/* arrays made with a length, filled from the front, from the back and not at all */
function rest() { for (var n = arguments.length, a = Array(n), k = 0; k < n; k++) a[k] = arguments[k]; return a; }
function back(n) { const a = new Array(n); for (let i = n - 1; i >= 0; i--) a[i] = i; return a; }
let c = 0; const keep = []; for (let i = 0; i < 30000; i++) { const r = rest(i, { i }, 'x'); c += r.length + r[1].i % 3; if (i % 500 === 0) keep.push(r); const b = back(i % 6); c += b.length; if (b.length > 2) c += b[2]; const e = Array(i % 4); c += e.length + (0 in e); e.push(1); c += e.length; }
out.push(c, keep.reduce((s, r) => s + r[0] + r[1].i + r.length, 0), JSON.stringify([Array(0), Array(2), rest(1, 2)]));
(globalThis.print || console.log)(out.join(' '));
