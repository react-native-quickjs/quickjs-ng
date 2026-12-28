// `length` of what is no plain array, string or typed array: of classes made from those, of objects with a value, a getter or nothing under that name,
// and what happens when one of these changes after the code was compiled
function assert(a, b, what) { if (!Object.is(a, b)) throw new Error(what + ": " + String(a) + " instead of " + String(b)); }
function throws(type, f, what) {
    try { f(); } catch (e) { if (!(e instanceof type)) throw e; return; }
    throw new Error(what + ": nothing was thrown");
}
// code of its own for each case: what one place saw before decides how it is compiled
const reader = () => new Function("o", "return o.length;"), named = () => new Function("o", "return o['length'];");
const sum = () => new Function("o", "let s = 0; for (let i = 0; i < o.length; i++) s += o[i]; return s;");
const hot = (f, make, value, what, n = 5000) => { for (let i = 0; i < n; i++) assert(f(make(i)), value(i), what); };

class Bytes extends Uint8Array { }
class Deep extends Bytes { }
class Shorts extends Int16Array { }
const all = [Bytes, Deep, Shorts, Uint8Array, Float64Array].map((C) => Array.from({ length: 9 }, (_, i) => new C(i)));
for (const make of [reader, named]) {
    for (const list of all) hot(make(), (i) => list[i % 9], (i) => i % 9, "one class");
    const f = make();
    hot(f, (i) => all[i % 5][i % 9], (i) => i % 9, "all classes at one place");
    assert(f([1, 2]), 2, "an array after them");
    assert(f("abc"), 3, "a string after them");
    assert(f({ length: "x" }), "x", "an object after them");
    assert(f({}), undefined, "an object without one");
    throws(TypeError, () => f(null), "null");
    // the shape of a typed array on an object that is none
    throws(TypeError, () => f(Object.create(Bytes.prototype)), "no typed array");
    const g = make();
    hot(g, (i) => all[0][i % 9], (i) => i % 9, "before the odd ones");
    throws(TypeError, () => g(Object.create(Bytes.prototype)), "no typed array, one class");
    assert(g(Reflect.construct(Float64Array, [3], Bytes)), 3, "another class of the same shape");
    hot(g, (i) => all[0][i % 9], (i) => i % 9, "after the odd ones");
}
{
    const f = sum(), b = Bytes.from([1, 2, 3, 4]);
    hot(f, () => b, () => 10, "a loop");
}
{   // a buffer that goes, or changes its size
    const f = reader(), b = new Bytes(new ArrayBuffer(16), 4, 8);
    hot(f, () => b, () => 8, "with a buffer");
    if (ArrayBuffer.prototype.transfer) { b.buffer.transfer(); assert(f(b), 0, "the buffer is gone"); }
    const r = new ArrayBuffer(8, { maxByteLength: 64 }), t = new Bytes(r), u = new Bytes(r, 4, 4), h = reader();
    if (r.resize) for (let i = 0; i < 6000; i++) {
        const n = 8 + i % 50;
        r.resize(n);
        assert(h(t), n, "a buffer that grows");
        if (i % 500 === 499) { r.resize(5); assert(h(u), 0, "out of bounds"); assert(h(t), 5, "smaller"); r.resize(8); assert(h(u), 4, "back"); }
    }
}
{   // names of the program's own
    let got = 0;
    class Getter { constructor(n) { this.n = n; } get length() { got++; return this.n; } }
    class Below extends Getter { }
    class Setter { set length(v) { } }
    hot(reader(), (i) => new Getter(i), (i) => i, "a getter");
    assert(got, 5000, "calls of the getter");
    hot(reader(), (i) => i & 1 ? new Getter(i) : new Below(i), (i) => i, "an inherited getter");
    hot(reader(), (i) => ({ length: i }), (i) => i, "a value");
    hot(reader(), (i) => i & 1 ? { length: i } : { a: 1, length: i }, (i) => i, "values at two places");
    hot(reader(), (i) => ({ length: i + 0.5 }), (i) => i + 0.5, "a fraction");
    hot(reader(), (i) => ({ length: "s" + i }), (i) => "s" + i, "a string");
    hot(reader(), () => ({ a: 1 }), () => undefined, "nothing");
    hot(reader(), () => new Setter(), () => undefined, "a setter alone");
    hot(reader(), () => (a, b) => a, () => 2, "a function");
    hot(reader(), (i) => new (class extends Array { })(i % 7), (i) => i % 7, "a class made from Array", 2000);
    hot(reader(), (i) => new String("x".repeat(i % 7)), (i) => i % 7, "a string object");
    hot(reader(), (i) => new Proxy({ length: i }, {}), (i) => i, "a proxy");
    (function () { hot(reader(), () => arguments, () => 3, "arguments"); })(1, 2, 3);
    const f = new Function("o", "let s = 0; for (let i = 0; i < 40; i++) s += o.length; return s;");
    hot(f, (i) => ({ length: 0.25 }), () => 10, "a fraction in a sum");
    hot(f, (i) => ({ length: "" }), () => "0", "text in a sum", 300);
}
{   // what changes later
    const f = reader(), o = new Bytes(5), p = new Bytes(6);
    hot(f, () => o, () => 5, "before");
    Object.defineProperty(p, "length", { value: 70 });
    assert(f(p), 70, "of its own");
    Object.defineProperty(Bytes.prototype, "length", { get() { return this.byteLength * 10; }, configurable: true });
    assert(f(o), 50, "a new getter near");
    hot(f, () => o, () => 50, "with the new getter");
    delete Bytes.prototype.length;
    assert(f(o), 5, "and gone again");
    hot(f, () => o, () => 5, "after that");
    const base = Object.getPrototypeOf(Uint8Array.prototype), was = Object.getOwnPropertyDescriptor(base, "length");
    const g = reader(), plain = new Uint8Array(4);
    hot(g, () => plain, () => 4, "a plain one");
    Object.defineProperty(base, "length", { get() { return -1; }, configurable: true });
    assert(f(o), -1, "the engine's getter replaced");
    assert(g(plain), -1, "the engine's getter replaced, a plain one");
    Object.defineProperty(base, "length", was);
    assert(f(o) + g(plain), 9, "and put back");
    Object.setPrototypeOf(Bytes.prototype, { length: 3 });
    assert(f(o), 3, "another prototype");
    Object.setPrototypeOf(Bytes.prototype, Uint8Array.prototype);
    assert(f(o), 5, "and the first one again");
}
