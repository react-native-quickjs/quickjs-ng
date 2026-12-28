// Typed arrays, buffers and views that are made in loops: of a length, over a buffer, by a class, and what they are after their buffer is let go
let bad = 0;
const eq = (what, is, want) => { if (is !== want) { bad++; console.log(`${what}: ${String(is)} instead of ${String(want)}`); } };
const kinds = [Uint8Array, Uint8ClampedArray, Int8Array, Int16Array, Uint16Array, Int32Array, Uint32Array, Float32Array, Float64Array, BigInt64Array, BigUint64Array];
class Sub extends Uint8Array { get twice() { return this.length * 2; } }
class Sized extends Uint8Array { constructor(n) { super(n); this.own = n; } }

function many(C, n, count) {
  let last, sum = 0;
  for (let i = 0; i < count; i++) {
    last = new C(n);
    if (n > 0) { sum += Number(last[0]) + Number(last[n - 1]); last[0] = last[n - 1] = typeof last[0] === 'bigint' ? 7n : 7; }
  }
  return [last, sum];
}
for (const C of kinds) {
  for (const n of [0, 1, 7, 8, 9, 64, 65, 200, 1000, 5000]) {
    const [a, sum] = many(C, n, 300);
    eq(C.name + ' ' + n + ' is zeros', sum, 0);
    eq(C.name + ' length', a.length, n);
    eq(C.name + ' bytes', a.buffer.byteLength, n * C.BYTES_PER_ELEMENT);
    eq(C.name + ' prototype', Object.getPrototypeOf(a), C.prototype);
    eq(C.name + ' offset', a.byteOffset, 0);
  }
}
eq('class', many(Sub, 5, 500)[0].twice, 10);
eq('class of its own', Object.getPrototypeOf(many(Sub, 5, 500)[0]), Sub.prototype);
eq('own field', many(Sized, 6, 500)[0].own, 6);

// lengths that are no small whole numbers
const lengths = [[undefined, 0], [null, 0], ['3', 3], [2.9, 2], [-0, 0], [true, 1], [{ valueOf() { return 4; } }, 0], [{ length: 2 }, 2]];
for (let k = 0; k < 200; k++) for (const [given, want] of lengths) eq('length ' + String(given), new Uint8Array(given).length, want);
for (const given of [-1, 2 ** 53, Infinity, 1n, Symbol()]) {
  for (let k = 0; k < 50; k++) {
    let e = null;
    try { new Uint8Array(given); } catch (x) { e = x; }
    eq('refused ' + String(given), e !== null && e.constructor, typeof given === 'bigint' || typeof given === 'symbol' ? TypeError : RangeError);
  }
}

// `prototype` of the class that is called with is read once, also when it is a getter or something else
{
  let reads = 0;
  const f = function () {}.bind();
  Object.defineProperty(f, 'prototype', { get() { reads++; return Sub.prototype; } });
  for (let k = 0; k < 100; k++) eq('getter', Object.getPrototypeOf(Reflect.construct(Uint8Array, [3], f)), Sub.prototype);
  eq('reads', reads, 100);
  function g() {}
  g.prototype = 5;
  for (let k = 0; k < 100; k++) eq('a number', Object.getPrototypeOf(Reflect.construct(Uint8Array, [3], g)), Uint8Array.prototype);
  g.prototype = Array.prototype;
  for (let k = 0; k < 100; k++) eq('an array', Object.getPrototypeOf(Reflect.construct(Uint8Array, [3], g)), Array.prototype);
}

// a buffer stays as long as one of its views, and is found from each
function left(i) { const b = new ArrayBuffer(16), a = new Uint8Array(b, 4, 8), d = new DataView(b, 2, 6); a[0] = i; return i & 1 ? a : d; }
const kept = [];
for (let i = 0; i < 3000; i++) kept[i % 50] = left(i);
if (globalThis.gc) gc();
for (let i = 2950; i < 3000; i++) {
  const v = kept[i % 50];
  eq('view of a buffer', i & 1 ? v[0] : v.getUint8(2), i & 255);
  eq('its buffer', v.buffer.byteLength, 16);
  eq('other view', new Uint8Array(v.buffer)[4], i & 255);
}
// the only one of its kind at a time: what the last one had for its prototype may be let go while the next is made
for (const size of [1, 40, 300]) {
  for (let i = 0; i < 20000; i++) {
    const a = new Float32Array(size), b = i % 3 === 0 ? { i, l: [i] } : null;
    if (a.length !== size || (b !== null && b.l[0] !== i)) eq('alone', a.length, size);
    if (i % 500 === 0) { const C = class extends Int16Array {}; eq('of a new class', Object.getPrototypeOf(new C(3)), C.prototype); }
  }
}
// rings of buffer and view
for (let i = 0; i < 2000; i++) { const a = new Uint16Array(8); a.buffer.view = a; a.self = a.buffer; }
// properties of their own, moved and resized buffers
{
  const a = new Uint8Array(12);
  for (let i = 0; i < 20; i++) a['p' + i] = i;
  a[3] = 9;
  for (let i = 0; i < 20; i++) eq('property', a['p' + i], i);
  const t = a.buffer.transfer ? a.buffer.transfer(40) : null;
  if (t) {
    eq('moved', a.length, 0);
    eq('moved bytes', new Uint8Array(t)[3], 9);
    eq('more bytes', new Uint8Array(t)[39], 0);
    const r = new ArrayBuffer(8, { maxByteLength: 100 }), v = new Uint8Array(r);
    v[7] = 5; r.resize(100); eq('grown', v.length + v[7] + v[99], 105);
    r.resize(4); eq('shrunk', v.length, 4);
    r.resize(8); eq('grown again', v[7], 0);
    const m = r.transfer(); eq('moved, still resizable', m.maxByteLength, 100);
    eq('no length', v.length, 0);
  }
}
console.log(bad === 0 ? 'new-typed-arrays: ok' : 'new-typed-arrays: ' + bad + ' wrong');
