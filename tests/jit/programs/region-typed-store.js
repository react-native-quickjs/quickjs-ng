var TRAIN = false;
const N = 128, types = [Int8Array, Uint8Array, Uint8ClampedArray, Int16Array, Uint16Array, Int32Array, Uint32Array, Float32Array, Float64Array];
const out = [], imm = typeof ArrayBuffer.prototype.transferToImmutable === "function";
function show(x) { return x === null || typeof x !== "object" ? String(x) : Array.prototype.map.call(x, (v) => Object.is(v, -0) ? "-0" : String(v)).join(); }
function go(name, f, x) { let r = ""; try { f(); } catch (e) { r = e.name; } out.push(name + " " + r + " " + show(x)); }
// one loop for each class and each kind of number, so that each has a profile of one class
const mem = types.map(() => new ArrayBuffer(N * 8, { maxByteLength: N * 16 }));
const kI8 = new Int8Array(mem[0]), kU8 = new Uint8Array(mem[1]), kC8 = new Uint8ClampedArray(mem[2]), kI16 = new Int16Array(mem[3]), kU16 = new Uint16Array(mem[4]);
const kI32 = new Int32Array(mem[5]), kU32 = new Uint32Array(mem[6]), kF32 = new Float32Array(mem[7]), kF64 = new Float64Array(mem[8]);
const ks = [kI8, kU8, kC8, kI16, kU16, kI32, kU32, kF32, kF64];
let A = 3, M = 0.5, n = N;
function ii8(x, n) { for (let i = 0; i < n; i++) x[i] = (i * A) | 0; }
function iu8(x, n) { for (let i = 0; i < n; i++) x[i] = (i * A) ^ 1; }
function ic8(x, n) { for (let i = 0; i < n; i++) x[i] = (i * A - 50) | 0; }
function ii16(x, n) { for (let i = 0; i < n; i++) x[i] = (i * A) ^ 3; }
function iu16(x, n) { for (let i = 0; i < n; i++) x[i] = (i * A) ^ 4; }
function ii32(x, n) { for (let i = 0; i < n; i++) x[i] = (i * A) ^ 5; }
function iu32(x, n) { for (let i = 0; i < n; i++) x[i] = (i * A) ^ 6; }
function if32(x, n) { for (let i = 0; i < n; i++) x[i] = (i * A) ^ 7; }
function if64(x, n) { for (let i = 0; i < n; i++) x[i] = (i * A) ^ 8; }
function di8(x, n) { for (let i = 0; i < n; i++) x[i] = i * M + 0.25; }
function du8(x, n) { for (let i = 0; i < n; i++) x[i] = i * M + 1.25; }
function dc8(x, n) { for (let i = 0; i < n; i++) x[i] = i * M - 2.25; }
function di16(x, n) { for (let i = 0; i < n; i++) x[i] = i * M + 3.25; }
function du16(x, n) { for (let i = 0; i < n; i++) x[i] = i * M + 4.25; }
function di32(x, n) { for (let i = 0; i < n; i++) x[i] = i * M + 5.25; }
function du32(x, n) { for (let i = 0; i < n; i++) x[i] = i * M + 6.25; }
function df32(x, n) { for (let i = 0; i < n; i++) x[i] = i * M + 7.25; }
function df64(x, n) { for (let i = 0; i < n; i++) x[i] = i * M + 8.25; }
function rmw(x, n) { for (let i = 0; i < n; i++) x[i] = x[i] * M + 1.5; }
function mov(x, y, n) { for (let i = 0; i < n; i++) x[i] = y[i] + 0.5; }
function one(x, i, v) { x[i] = v; }
const fi = [ii8, iu8, ic8, ii16, iu16, ii32, iu32, if32, if64], fd = [di8, du8, dc8, di16, du16, di32, du32, df32, df64];
const kin = [() => ii8(kI8, n), () => iu8(kU8, n), () => ic8(kC8, n), () => ii16(kI16, n), () => iu16(kU16, n), () => ii32(kI32, n), () => iu32(kU32, n), () => if32(kF32, n), () => if64(kF64, n)];
const kdn = [() => di8(kI8, n), () => du8(kU8, n), () => dc8(kC8, n), () => di16(kI16, n), () => du16(kU16, n), () => di32(kI32, n), () => du32(kU32, n), () => df32(kF32, n), () => df64(kF64, n)];
const krw = () => rmw(kF64, n), kmv = () => mov(kF64, kF32, n), kon = () => { for (let i = 0; i < 64; i++) one(kF64, i, i + 0.5); };
// arrays held in bindings, replaced later
let B = kF64, C = kI32, D = kC8;
const inl = [() => df64(B, n), () => ii32(C, n), () => dc8(D, n), () => rmw(B, n)];
function kall() {
    for (let j = 0; j < 9; j++) { go("ki" + j, kin[j], ks[j]); go("kd" + j, kdn[j], ks[j]); }
    go("krw", krw, kF64); go("kmv", kmv, kF64); go("kon", kon, kF64);
}
function each(x, m) {
    const keep = [B, C, D]; B = C = D = x; n = m;
    for (let j = 0; j < inl.length; j++) go("inl" + j, inl[j], x);
    [B, C, D] = keep; n = N;
    for (const f of fi) go(f.name, () => f(x, m), x);
    for (const f of fd) go(f.name, () => f(x, m), x);
    go("rmw", () => rmw(x, m), x); go("one", () => one(x, 1, 7.5), x); go("one", () => one(x, 1, 7), x);
}
for (let k = 0; k < 400; k++) {
    for (let j = 0; j < 9; j++) { kin[j](); kdn[j](); fi[j](ks[j], N); fd[j](ks[j], N); }
    krw(); kmv(); kon(); rmw(kF64, N);
    for (let j = 0; j < inl.length; j++) inl[j]();
}
function odd() {
    kall();
    // every conversion: numbers past each class's range, NaN, infinities, halves, -0
    for (const [a, m] of [[3, 0.5], [-7, -1.5], [1e6, 1e9], [-1e6, -1e9], [1 << 30, 1e300], [0, NaN], [1, Infinity], [1, -Infinity], [1, -0], [0.5, 0.1]]) { A = a; M = m; kall(); }
    A = 3; M = 0.5;
    // past the end, other classes and other kinds of object
    for (const T of types) { each(new T(8), 8); each(new T(8), 11); each(new T(0), 2); }
    for (const x of [[1, 2, 3], [1, , 3], [], { 0: 1, length: 2 }, "123", null, Object.freeze([1, 2])]) each(x, 3);
    // buffers that shrink, grow and go away
    for (const size of [64, N * 16, 0, N * 8]) { for (const m of mem) m.resize(size); kall(); }
    { const t = new Float64Array(new ArrayBuffer(64), 8, 4); each(t, 4); each(t, 8); out.push(show(new Float64Array(t.buffer))); }
    // an immutable buffer: no store reaches it
    if (imm) for (const T of types) { const b = new T(8).fill(9).buffer.transferToImmutable(), x = new T(b); each(x, 8); each(new T(b, 0, 2), 4); out.push(show(x)); }
    for (const m of mem) m.transfer(); kall();
}
if (!TRAIN) odd();
globalThis.result = out.join("\n");
result;
