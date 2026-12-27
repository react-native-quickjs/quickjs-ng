import { assert, assertThrows, assertArrayEquals } from "./assert.js";

// structuredClone: what is cloned, what is refused, and the transfer of buffers
const C = structuredClone;
function refused(f, name = "DataCloneError") {
    let e;
    try { f(); } catch (x) { e = x; }
    assert(e !== undefined && e.name === name, true, `${name} and not ${e} for ${f}`);
    if (name === "DataCloneError") assert(e instanceof DOMException && e.code === 25);
}

// primitives and their objects
for (const v of [undefined, null, true, 1, -0, NaN, 1.5, "s", 10n, 1n << 80n]) assert(Object.is(C(v), v));
for (const v of [new String("ab"), new Number(-0), new Boolean(false), Object(5n)]) {
    const c = C(v);
    assert(c !== v && Object.getPrototypeOf(c) === Object.getPrototypeOf(v) && Object.is(c.valueOf(), v.valueOf()));
}
assert(C(new Date(5)).getTime(), 5);
assert(Number.isNaN(C(new Date(NaN)).getTime()));
const re = /a(b)/giu;
re.lastIndex = 3, re.x = 1;
const rc = C(re);
assert(rc.source === "a(b)" && rc.flags === "giu" && rc.lastIndex === 0 && !("x" in rc) && rc.exec("AB")[1] === "B");

// objects: own enumerable properties with string keys, as plain data of a plain object
class A { x = 1; #p = 2; get y() { return 3; } }
let c = C(new A);
assert(Object.getPrototypeOf(c) === Object.prototype && JSON.stringify(c) === '{"x":1}');
c = C(Object.defineProperties({ [Symbol()]: 1, 5: 2 }, { h: { value: 1 }, g: { get() { return this[5]; }, enumerable: true } }));
assert(Reflect.ownKeys(c).join(), "5,g");
assert(JSON.stringify(Object.getOwnPropertyDescriptor(c, "g")), '{"value":2,"writable":true,"enumerable":true,"configurable":true}');
c = C(JSON.parse('{"__proto__":{"a":1}}'));
assert(Object.hasOwn(c, "__proto__") && Object.getPrototypeOf(c) === Object.prototype);
assert(JSON.stringify(C(Object.freeze({ a: Object.freeze([1]) }))), '{"a":[1]}');
C(Object.freeze([1])).push(2);

// arrays
const holes = [1, , 3];
holes.x = 5, holes.length = 6;
c = C(holes);
assert(Array.isArray(c) && c.length === 6 && Object.keys(c).join() === "0,2,x" && c.x === 5);
assertArrayEquals(C([1, 2, 3]), [1, 2, 3]);
assertArrayEquals(C([1.5, 2, "x", null]), [1.5, 2, "x", null]);
const sparse = [];
sparse[4000000000] = 1;
c = C(sparse);
assert(c.length === 4000000001 && c[4000000000] === 1 && Object.keys(c).length === 1);
c = C(Object.assign([], { length: 1e9 }));
assert(c.length, 1e9);

// one object stays one object, also in a cycle
const o = { n: [] };
o.self = o, o.n.push(o, o.n), o.m = new Map([[o, o.n]]), o.s = new Set([o.n]);
c = C(o);
assert(c !== o && c.self === c && c.n[0] === c && c.n[1] === c.n && c.m.get(c) === c.n && c.s.has(c.n) && c.m.size === 1);

// code of the program that changes what is cloned
c = C({ get a() { delete this.b; this.c = 1; return 1; }, b: 2, d: 3 });
assert(JSON.stringify(c), '{"a":1,"d":3}');
const m = new Map([[{ get x() { m.set(5, 6); m.delete(3); return 1; } }, 2], [3, 4]]);
c = C(m);
assert(c.size === 2 && c.get(3) === 4);
const arr = [{ get x() { arr.length = 2; arr.push(7); return 1; } }, 2, 3, 4];
c = C(arr);
assert(c.length === 4 && c[1] === 2 && c[2] === 7 && !(3 in c));
class E1 extends Error {}
let thrown;
try { C({ get x() { throw new E1; } }); } catch (e) { thrown = e; }
assert(thrown instanceof E1);

// errors
const te = new TypeError("m", { cause: { a: 1 } });
te.extra = 1;
c = C(te);
assert(c instanceof TypeError && Error.isError(c) && c.message === "m" && c.cause !== te.cause && c.cause.a === 1 && !("extra" in c) && c.stack === te.stack);
assert(!Object.getOwnPropertyDescriptor(c, "message").enumerable);
c = C(new AggregateError([1], "m"));
assert(Object.getPrototypeOf(c) === Error.prototype && !("errors" in c));
c = C(Object.assign(new Error, { name: "RangeError" }));
assert(c instanceof RangeError && !Object.hasOwn(c, "message") && !Object.hasOwn(c, "name"));
c = C(Object.assign(new Error("a"), { name: "Mine", message: 5 }));
assert(Object.getPrototypeOf(c) === Error.prototype && c.message === "5");
const ce = new Error("a");
ce.cause = ce;
c = C(ce);
assert(c !== ce && c.cause === c);
c = C(new DOMException("m", "AbortError"));
assert(c instanceof DOMException && c.name === "AbortError" && c.message === "m" && c.code === 20);

// what has no clone
for (const v of [() => {}, class {}, Symbol("x"), Object(Symbol("x")), Promise.resolve(), new Proxy({}, {}), new Proxy([], {}), new WeakMap, new WeakSet,
                 new WeakRef({}), (function () { return arguments; })(1), new Map().entries(), [].values(), (function* () {})(),
                 new FinalizationRegistry(() => {})]) {
    refused(() => C(v));
    refused(() => C([{ v }]));
}
refused(() => C(Object.assign(new Error, { cause() {} })));
let deep = {};
for (let i = 0; i < 1e6; i++) deep = { deep };
refused(() => C(deep), "RangeError");
for (; deep; deep = deep.deep);

// buffers and views
const buf = new Uint8Array([1, 2, 3, 4, 5, 6, 7, 8]).buffer;
c = C({ v: new Uint8Array(buf, 4, 2), w: new Uint16Array(buf, 2), d: new DataView(buf, 1, 3), buf });
assert(c.buf !== buf && c.v.buffer === c.buf && c.w.buffer === c.buf && c.d.buffer === c.buf);
assert(c.v.join() === "5,6" && c.v.byteOffset === 4 && c.w.length === 3 && c.d.byteLength === 3 && c.d.getUint8(0) === 2);
c.v[0] = 9;
assert(new Uint8Array(buf)[4], 5);
for (const T of [Int8Array, Uint8Array, Uint8ClampedArray, Int16Array, Uint16Array, Int32Array, Uint32Array, Float16Array, Float32Array, Float64Array]) {
    c = C(new T([1, 2]));
    assert(c.constructor === T && c.join() === "1,2");
}
assert(C(new BigInt64Array([-1n]))[0] === -1n && C(new BigUint64Array([1n]))[0] === 1n && C(new Uint8Array).length === 0);
const rab = new ArrayBuffer(8, { maxByteLength: 16 });
c = C({ v: new Uint8Array(rab, 4), w: new DataView(rab, 2), f: new Uint8Array(rab, 0, 4), rab });
c.rab.resize(12);
assert(c.rab.maxByteLength === 16 && c.v.length === 8 && c.w.byteLength === 10 && c.f.length === 4 && rab.byteLength === 8);
for (const T of [Uint8Array, DataView]) {
    const b = new ArrayBuffer(8, { maxByteLength: 16 }), v = new T(b, 4, 4);
    b.resize(5);
    refused(() => C(v));
    b.resize(8);
    assert(C(v).byteLength, 4);
}
const gone = new ArrayBuffer(4), goneView = new Uint8Array(gone);
gone.transfer();
refused(() => C(gone));
refused(() => C(goneView));
refused(() => { const b = new ArrayBuffer(4); C([b, { get x() { b.transfer(); } }, new Uint8Array(b)]); });
if (ArrayBuffer.prototype.transferToImmutable) assert(C(new ArrayBuffer(4).transferToImmutable()).immutable);

// the memory of a SharedArrayBuffer is that of the clone too
if (typeof SharedArrayBuffer === "function") {
    const sab = new SharedArrayBuffer(8, { maxByteLength: 16 }), shared = C({ sab, v: new Uint8Array(sab) });
    new Uint8Array(sab)[1] = 9;
    assert(shared.sab !== sab && shared.v[1] === 9 && shared.v.buffer === shared.sab);
    refused(() => C(sab, { transfer: [sab] }));
}

// transfer
function moved(b) { return b.detached && b.byteLength === 0; }
let b = new ArrayBuffer(8), v = new Uint8Array(b, 4);
v[0] = 7;
c = C({ v, b, d: new DataView(b, 4) }, { transfer: [b] });
assert(c.v[0] === 7 && c.v.byteOffset === 4 && c.b === c.v.buffer && c.d.getUint8(0) === 7 && moved(b) && v.length === 0);
c.v[1] = 8;
assert(c.d.getUint8(1) === 8 && new Uint8Array(c.b.transfer(16))[5] === 8 && c.v.length === 0);
b = new ArrayBuffer(8, { maxByteLength: 1 << 20 }), v = new Uint8Array(b);
c = C({ v, x: { get x() { b.resize(1 << 20); v[9] = 9; return 1; } }, w: new Uint8Array(b, 8), get y() { b.resize(1 << 19); return 1; } }, { transfer: new Set([b]) });
assert(c.v.length === 1 << 19 && c.v[9] === 9 && c.w[1] === 9 && moved(b));
c.v.buffer.resize(1 << 20);
assert(c.w.length, (1 << 20) - 8);
b = new ArrayBuffer(0);
assert(C(b, { transfer: [b] }).byteLength === 0 && b.detached);
b = new ArrayBuffer(8);
assert(C(1, { transfer: [b] }) === 1 && moved(b));
// nothing moves when there is an error
b = new ArrayBuffer(8), v = new Uint8Array(b);
v[0] = 5;
refused(() => C({ b, v, f() {} }, { transfer: [b] }));
refused(() => C(b, { transfer: [b, b] }));
refused(() => C(b, { transfer: [b, {}] }));
refused(() => C(b, { transfer: [v] }));
refused(() => C(b, { transfer: [b, gone] }));
refused(() => C(b, { transfer: [b, 1] }), "TypeError");
const b2 = new ArrayBuffer(8);
refused(() => C([b, b2, { get x() { b2.transfer(); } }], { transfer: [b, b2] }));
assert(!b.detached && b.byteLength === 8 && v[0] === 5);

// the arguments
refused(() => C(), "TypeError");
for (const bad of [1, "x", { transfer: 1 }, { transfer: null }, { transfer: "ab" }, { transfer: {} }]) refused(() => C(1, bad), "TypeError");
assert(C(1, null) === 1 && C(1, {}) === 1 && C(1, { transfer: [] }) === 1);
assert(C.length === 1 && C.name === "structuredClone" && !Object.hasOwn(C, "prototype"));
assertThrows(TypeError, () => new C(1));

// a module of WebAssembly; its memory's buffer is copied and never moved
if (typeof WebAssembly === "object") {
    const mod = new WebAssembly.Module(new Uint8Array([0, 97, 115, 109, 1, 0, 0, 0])), mc = C({ mod }).mod;
    assert(mc !== mod && mc instanceof WebAssembly.Module && new WebAssembly.Instance(mc) instanceof WebAssembly.Instance);
    const mem = new WebAssembly.Memory({ initial: 1 });
    refused(() => C(mem));
    assert(C(mem.buffer).byteLength, 65536);
    refused(() => C(1, { transfer: [mem.buffer] }));
    assert(!mem.buffer.detached);
}
