// new X(buffer, offset, length) and subarray(): the short way for plain cases gives what the long way gives, and stands back when anything could be noticed
function assert(a, b, what) { if (!Object.is(a, b)) throw new Error(what + ": " + String(a) + " instead of " + String(b)); }
function throws(type, f, what) {
    try { f(); } catch (e) { if (!(e instanceof type)) throw new Error(what + ": " + e); return; }
    throw new Error(what + ": nothing was thrown");
}
function check(t, C, proto, buffer, offset, length, what) {
    assert(Object.getPrototypeOf(t), proto, what + ", prototype"); assert(t.buffer, buffer, what + ", buffer");
    assert(t.byteOffset, offset, what + ", offset"); assert(t.length, length, what + ", length"); assert(t.byteLength, length * C.BYTES_PER_ELEMENT, what + ", bytes");
    assert(Object.prototype.toString.call(t), "[object " + C.name + "]", what + ", class");
}
class Fast extends Uint8Array { constructor(b, o, l) { super(b, o, l); } }
class Plain extends Uint8Array { }
class Field extends Uint8Array { extra = 5; }
const kinds = [Int8Array, Uint8Array, Uint8ClampedArray, Int16Array, Uint16Array, Int32Array, Uint32Array, Float32Array, Float64Array, BigInt64Array, BigUint64Array];
const ab = new ArrayBuffer(64), bytes = new Uint8Array(ab);
for (let i = 0; i < 64; i++) bytes[i] = i;
for (let n = 0; n < 300; n++) {
    for (const C of kinds) {
        const s = C.BYTES_PER_ELEMENT;
        check(new C(ab, 2 * s, 3), C, C.prototype, ab, 2 * s, 3, "new " + C.name);
        check(new C(ab, 64, 0), C, C.prototype, ab, 64, 0, "empty at the end");
        check(new C(ab, 8), C, C.prototype, ab, 8, 56 / s, "without a length");
        const t = new C(ab, 8, 40 / s), u = t.subarray(1, 3);
        check(u, C, C.prototype, ab, 8 + s, 2, "subarray");
        u[0] = s === 8 && C.name.startsWith("Big") ? 7n : 7; assert(t[1], u[0], "the same memory");
        check(t.subarray(-2), C, C.prototype, ab, 48 - 2 * s, 2, "from the end");
        check(t.subarray(3, 1), C, C.prototype, ab, 8 + 3 * s, 0, "nothing");
        check(t.subarray(), C, C.prototype, ab, 8, 40 / s, "all");
        check(Reflect.construct(C, [ab, 0, 1], Fast), C, Fast.prototype, ab, 0, 1, "another prototype");
        if (s > 1) throws(RangeError, () => new C(ab, 1, 1), "an offset between elements");
        throws(RangeError, () => new C(ab, 8, 56 / s + 1), "too long"); throws(RangeError, () => new C(ab, 72, 0), "behind the end"); throws(RangeError, () => new C(ab, -s, 1), "before the start");
    }
    check(new Fast(ab, 8, 16), Uint8Array, Fast.prototype, ab, 8, 16, "a class"); check(new Plain(ab, 8, 16), Uint8Array, Plain.prototype, ab, 8, 16, "a class without a constructor");
    const f = new Field(ab, 4, 4); check(f, Uint8Array, Field.prototype, ab, 4, 4, "a class with a field"); assert(f.extra, 5, "the field");
    const fs = new Fast(ab, 8, 16).subarray(2, 4); check(fs, Uint8Array, Fast.prototype, ab, 10, 2, "subarray of a class"); assert(fs.constructor, Fast, "its class");
    check(Reflect.construct(Int16Array, [ab, 0, 2], Int8Array), Int16Array, Int8Array.prototype, ab, 0, 2, "the prototype of another builtin");
}
// what can be noticed
const log = [];
const num = (name, v) => ({ valueOf() { log.push(name); return v; } });
class Told extends Uint8Array { static get [Symbol.species]() { log.push("species"); return Fast; } }
check(new Uint8Array(ab, num("offset", 4), num("length", 5)), Uint8Array, Uint8Array.prototype, ab, 4, 5, "values that are asked"); assert(log.join(), "offset,length", "the order");
log.length = 0; check(new Told(ab, 0, 8).subarray(1, 2), Uint8Array, Fast.prototype, ab, 1, 1, "a species"); assert(log.join(), "species", "asked once");
const odd = function () { }; odd.prototype = Object.create(Uint8Array.prototype); const target = new Proxy(odd, { get(t, k, r) { if (k === "prototype") log.push("prototype"); return Reflect.get(t, k, r); } });
log.length = 0; check(Reflect.construct(Uint8Array, [ab, 0, 1], target), Uint8Array, odd.prototype, ab, 0, 1, "a proxy as new.target"); assert(log.join(), "prototype", "asked once");
odd.prototype = 5; check(Reflect.construct(Uint8Array, [ab, 0, 1], odd), Uint8Array, Uint8Array.prototype, ab, 0, 1, "a prototype that is no object");
const own = new Uint8Array(ab, 0, 8); own.constructor = { [Symbol.species]: Int8Array }; check(own.subarray(1, 3), Int8Array, Int8Array.prototype, ab, 1, 2, "a constructor of its own");
const was = Uint8Array.prototype.constructor, near = new Uint8Array(ab, 0, 8);
Uint8Array.prototype.constructor = Fast; check(near.subarray(1, 3), Uint8Array, Fast.prototype, ab, 1, 2, "another constructor on the prototype");
Uint8Array.prototype.constructor = undefined; check(near.subarray(1, 3), Uint8Array, Uint8Array.prototype, ab, 1, 2, "none"); Uint8Array.prototype.constructor = was;
Object.defineProperty(Uint8Array, Symbol.species, { value: Int8Array, configurable: true }); check(near.subarray(1, 3), Int8Array, Int8Array.prototype, ab, 1, 2, "a species of its own"); delete Uint8Array[Symbol.species];
const base = Object.getPrototypeOf(Uint8Array), getter = Object.getOwnPropertyDescriptor(base, Symbol.species);
Object.defineProperty(base, Symbol.species, { get() { return Fast; }, configurable: true }); check(near.subarray(1, 3), Uint8Array, Fast.prototype, ab, 1, 2, "a species of all"); Object.defineProperty(base, Symbol.species, getter);
check(near.subarray(1, 3), Uint8Array, Uint8Array.prototype, ab, 1, 2, "as at first");
// buffers that go or change
if (ArrayBuffer.prototype.transfer) {
    const b = new ArrayBuffer(16), t = new Uint8Array(b, 4, 8); b.transfer();
    throws(TypeError, () => new Uint8Array(b, 0, 0), "a buffer that is gone"); throws(TypeError, () => new Fast(b, 0, 0), "a buffer that is gone, a class"); throws(TypeError, () => t.subarray(0, 0), "subarray of one that is gone");
    const c = new ArrayBuffer(16), u = new Uint8Array(c, 4, 8); throws(TypeError, () => u.subarray({ valueOf() { c.transfer(); return 0; } }, 1), "gone while the start is asked");
}
if (ArrayBuffer.prototype.resize) {
    const r = new ArrayBuffer(16, { maxByteLength: 32 }), all = new Uint8Array(r), t = new Uint8Array(r, 4, 8), end = all.subarray(2), part = all.subarray(2, 6);
    r.resize(24); assert(all.length, 24, "follows"); assert(end.length, 22, "subarray without an end follows"); assert(part.length, 4, "one with an end does not"); assert(t.length, 8, "nor one with a length");
    r.resize(8); assert(t.length, 0, "out of bounds"); throws(RangeError, () => new Uint8Array(r, 4, 8), "no room any more"); check(new Uint8Array(r, 4, 4), Uint8Array, Uint8Array.prototype, r, 4, 4, "room"); r.resize(16); assert(t.length, 8, "and back");
}
if (typeof SharedArrayBuffer !== "undefined") { const s = new SharedArrayBuffer(16); check(new Uint8Array(s, 4, 8).subarray(1, 3), Uint8Array, Uint8Array.prototype, s, 5, 2, "shared memory"); }
