// Loads and stores of every size, the borders of the memory, growing it, checks that are left out or moved.
import { Mod, O, I32, I64, F32, F64, i32, i64, f64, get, set, tee, loop, iff, brIf, memSize, memGrow } from './asm.js';
import { eq, ok, traps, throws, done } from './lib.js';

const OUT = 'memory access out of bounds', PAGE = 65536;
const loads = {
  i32_load: [I32, 4, 'getInt32'], i64_load: [I64, 8, 'getBigInt64'], f32_load: [F32, 4, 'getFloat32'], f64_load: [F64, 8, 'getFloat64'],
  i32_load8_s: [I32, 1, 'getInt8'], i32_load8_u: [I32, 1, 'getUint8'], i32_load16_s: [I32, 2, 'getInt16'], i32_load16_u: [I32, 2, 'getUint16'],
  i64_load8_s: [I64, 1, 'getInt8'], i64_load8_u: [I64, 1, 'getUint8'], i64_load16_s: [I64, 2, 'getInt16'], i64_load16_u: [I64, 2, 'getUint16'],
  i64_load32_s: [I64, 4, 'getInt32'], i64_load32_u: [I64, 4, 'getUint32'],
};
const stores = {
  i32_store: [I32, 4], i64_store: [I64, 8], f32_store: [F32, 4], f64_store: [F64, 8], i32_store8: [I32, 1], i32_store16: [I32, 2],
  i64_store8: [I64, 1], i64_store16: [I64, 2], i64_store32: [I64, 4],
};
const offs = [0, 1, 7, 100, 4096, 65530, 65535];

{
  const m = new Mod();
  m.memory(1, 3, 'mem');
  for (const [n, [t]] of Object.entries(loads)) {
    offs.forEach((o, i) => m.func([I32], [t], [], [get(0), O[n](o)], `${n}${i}`));
    m.func([], [t], [], [i32(24), O[n](8)], `${n}c`);
  }
  for (const [n, [t]] of Object.entries(stores)) {
    offs.forEach((o, i) => m.func([I32, t], [], [], [get(0), get(1), O[n](o)], `${n}${i}`));
    m.func([I32], [], [], [get(0), t === I32 ? i32(-2) : t === I64 ? i64(-2) : t === F64 ? f64(-2) : [0x43, 0, 0, 0, 0xc0], O[n](3)], `${n}c`);
  }
  const e = m.make(), view = new DataView(e.mem.buffer), bytes = new Uint8Array(e.mem.buffer);
  for (let i = 0; i < PAGE; i++) bytes[i] = (i * 167 + (i >> 8) * 31) & 255;
  for (const [n, [t, size, g]] of Object.entries(loads)) {
    offs.forEach((o, i) => {
      const f = e[`${n}${i}`];
      for (const a of [0, 1, 2, 3, 5, 1000, PAGE - o - size, PAGE - o - size - 1])
        if (a >= 0 && a + o + size <= PAGE) {
          const w = view[g](a + o, true);
          eq(f(a), t === I64 ? BigInt(w) : w, `${n} ${a}+${o}`);
        }
      for (const a of [PAGE - o - size + 1, PAGE - o, PAGE, PAGE * 2, 0x7fffffff, -1, -o, -size, -0x80000000])
        if ((a >>> 0) + o + size > PAGE) traps(() => f(a), OUT, `${n} ${a}+${o}`);
    });
    const w = view[g](32, true);
    eq(e[`${n}c`](), t === I64 ? BigInt(w) : w, `${n} constant address`);
  }
  for (const [n, [t, size]] of Object.entries(stores)) {
    const v = t === I32 ? -0x12345679 : t === I64 ? -0x123456789abcdef1n : t === F32 ? Math.fround(-1.7e10) : -1.7e100;
    const want = new DataView(new ArrayBuffer(8));
    if (t === I32) want.setInt32(0, v, true);
    else if (t === I64) want.setBigInt64(0, v, true);
    else if (t === F32) want.setFloat32(0, v, true);
    else want.setFloat64(0, v, true);
    offs.forEach((o, i) => {
      const f = e[`${n}${i}`];
      for (const a of [0, 1, 3, 1000, PAGE - o - size])
        if (a >= 0 && a + o + size <= PAGE) {
          const at = a + o, old = bytes.slice(Math.max(0, at - 8), at + 16), from = Math.max(0, at - 8);
          f(a, v);
          for (let k = 0; k < old.length; k++) {
            const j = from + k - at;
            eq(bytes[from + k], j >= 0 && j < size ? want.getUint8(j) : old[k], `${n} ${a}+${o} byte ${j}`);
          }
        }
      const last = bytes.slice(PAGE - 16);
      for (const a of [PAGE - o - size + 1, PAGE, -1, -0x80000000]) if ((a >>> 0) + o + size > PAGE) traps(() => f(a, v), OUT, `${n} ${a}+${o}`);
      last.forEach((b, k) => eq(bytes[PAGE - 16 + k], b, 'a store that trapped wrote nothing'));
    });
    e[`${n}c`](100);
  }
}

// offsets that do not fit a signed 32-bit number, and a sum that must not wrap
{
  const m = new Mod();
  m.memory(1);
  for (const o of [0x7ffffffc, 0x7fffffff, 0x80000000, 0xfffffffc, 0xffffffff]) {
    m.func([I32], [I32], [], [get(0), O.i32_load(o)], `l${o}`);
    m.func([I32], [], [], [get(0), i32(1), O.i32_store8(o)], `s${o}`);
  }
  const e = m.make();
  for (const [n, f] of Object.entries(e)) for (const a of [0, 1, 4, -1, -4, 0x7fffffff, -0x80000000]) traps(() => f(a), OUT, `${n} ${a}`);
}

// growing: sizes, the old buffer, what was there, what is new, the maximum
{
  const m = new Mod();
  m.memory(1, 5, 'mem');
  m.func([], [I32], [], [memSize], 'size');
  m.func([I32], [I32], [], [get(0), memGrow], 'grow');
  m.func([I32], [I32], [], [get(0), O.i32_load()], 'load');
  // the memory grows between two accesses of the same function
  m.func([I32], [I32], [], [get(0), i32(41), O.i32_store(), i32(1), memGrow, O.drop, get(0), i32(PAGE), O.i32_add, i32(1), O.i32_store(), get(0), O.i32_load(),
    get(0), i32(PAGE), O.i32_add, O.i32_load(), O.i32_add], 'between');
  const e = m.make(), old = e.mem.buffer;
  eq(old.byteLength, PAGE);
  ok(e.mem.buffer === old, 'the buffer stays the same object');
  eq(e.size(), 1);
  traps(() => e.load(PAGE), OUT);
  eq(e.between(16), 42, 'grow between accesses');
  eq(old.byteLength, 0, 'the old buffer is detached');
  eq(e.size(), 2);
  eq(e.mem.buffer.byteLength, 2 * PAGE);
  eq(e.load(16), 41);
  eq(e.load(PAGE), 0);
  eq(e.grow(4), -1, 'over the maximum');
  eq(e.grow(-1), -1);
  const b = e.mem.buffer;
  eq(e.grow(0), 2);
  eq(b.byteLength, 0, 'growing by nothing detaches as well');
  eq(e.mem.grow(1), 2);
  eq(e.size(), 3);
  eq(e.load(3 * PAGE - 4), 0);
  throws(() => e.mem.grow(3), RangeError);
  eq(e.grow(2), 3);
  eq(e.grow(1), -1);
  throws(() => e.mem.buffer.transfer(), TypeError);
  eq(e.mem.buffer.byteLength, 5 * PAGE, 'a refused transfer changes nothing');
}

// one memory, two instances: both see it grow
{
  const mem = new WebAssembly.Memory({ initial: 1, maximum: 10 });
  const m = new Mod();
  m.importMemory('e', 'm', 1);
  m.func([I32], [I32], [], [get(0), memGrow], 'grow');
  m.func([I32], [I32], [], [get(0), O.i32_load()], 'load');
  m.func([I32, I32], [], [], [get(0), get(1), O.i32_store()], 'store');
  const mod = m.module(), a = new WebAssembly.Instance(mod, { e: { m: mem } }).exports, b = new WebAssembly.Instance(mod, { e: { m: mem } }).exports;
  traps(() => b.load(PAGE), OUT);
  eq(a.grow(1), 1);
  a.store(PAGE, 5);
  eq(b.load(PAGE), 5);
  new Int32Array(mem.buffer)[3] = 77;
  eq(b.load(12), 77);
  mem.grow(1);
  eq(a.load(3 * PAGE - 4), 0);
}

// accesses whose checks can be joined, or go in front of a loop: the trap still comes at the right moment
{
  const m = new Mod();
  m.memory(1, 1, 'mem');
  // the second store is outside: the first one has to be done
  m.func([I32], [], [], [get(0), i32(1), O.i32_store(), get(0), i32(2), O.i32_store(4), get(0), i32(3), O.i32_store(8)], 'three');
  m.func([I32], [I32], [], [get(0), O.i32_load(8), get(0), O.i32_load(0), O.i32_add, get(0), O.i32_load(4), O.i32_add], 'sum');
  // the load of an address that does not change, in a loop that writes a count first
  m.func([I32, I32], [I32], [I32, I32], [loop(undefined, i32(0), get(2), i32(1), O.i32_add, tee(2), O.i32_store(), get(3), get(0), O.i32_load(), O.i32_add, set(3),
    get(2), get(1), O.i32_lt_s, brIf(0)), get(3)], 'late');
  m.func([I32, I32], [I32], [I32, I32], [loop(undefined, get(3), get(0), O.i32_load(), O.i32_add, set(3),
    get(2), i32(1), O.i32_add, tee(2), get(1), O.i32_lt_s, brIf(0)), get(3)], 'early');
  // a loop that may run no time at all
  m.func([I32, I32], [I32], [I32], [get(1), iff(undefined, [loop(undefined, get(2), get(0), O.i32_load(), O.i32_add, set(2),
    get(1), i32(1), O.i32_sub, tee(1), brIf(0))], []), get(2)], 'guarded');
  m.func([I32], [I32], [], [get(0), i32(0xffc), O.i32_and, O.i32_load(100)], 'masked');
  m.func([I32], [I32], [], [get(0), i32(17), O.i32_shr_u, O.i32_load(100)], 'shifted');
  m.func([I32], [I32], [], [get(0), i32(0xfffc), O.i32_and, O.i32_load(100)], 'wide');
  const e = m.make(), w = new Int32Array(e.mem.buffer);
  e.three(0);
  eq(e.sum(0), 6);
  w.fill(0);
  traps(() => e.three(PAGE - 8), OUT);
  eq(w[PAGE / 4 - 2], 1, 'the first store');
  eq(w[PAGE / 4 - 1], 2, 'the second store');
  w.fill(0);
  traps(() => e.late(PAGE, 5), OUT);
  eq(w[0], 1, 'the store in front of the trap');
  w[5] = 3;
  eq(e.late(20, 4), 12);
  eq(e.early(20, 4), 12);
  traps(() => e.early(PAGE - 3, 4), OUT);
  eq(e.guarded(-4, 0), 0, 'a loop that does not run does not trap');
  eq(e.guarded(20, 3), 9);
  traps(() => e.guarded(-4, 1), OUT);
  w[25] = 9;
  eq(e.masked(0x7ffff000), 9);
  eq(e.shifted(0), 9);
  eq(e.masked(-1), w[(0xffc + 100) / 4]);
  traps(() => e.wide(0xfffc), OUT);
}

// no memory at first, a store narrower than its value, a value that is loaded and stored in one go
{
  const m = new Mod();
  m.memory(0, 1, 'mem');
  m.func([], [I32], [], [i32(0), O.i32_load8_u()], 'load');
  m.func([], [I32], [], [i32(1), memGrow], 'grow');
  m.func([I32, I32], [], [], [get(1), get(0), O.i64_load(), O.i64_store()], 'copy');
  m.func([I32], [], [], [get(0), get(0), O.i64_extend_i32_s, O.i64_store32(4)], 'narrow');
  const e = m.make();
  eq(e.mem.buffer.byteLength, 0);
  traps(e.load, OUT);
  eq(e.grow(), 0);
  eq(e.load(), 0);
  const v = new DataView(e.mem.buffer);
  v.setBigInt64(1, 0x1122334455667788n);
  e.copy(1, 11);
  eq(v.getBigInt64(11), 0x1122334455667788n);
  e.narrow(64);
  eq(v.getBigInt64(68, true), 64n);
}

// a constant in the address and an offset that together are the greatest int: the last byte is behind it
{
  const m = new Mod();
  m.memory(1, 1, 'mem');
  const at = c => [get(0), i32(255), O.i32_and, i32(c), O.i32_add];
  m.func([I32], [], [], [...at(7), i32(-1), O.i32_store(0x7ffffff8)], 'store');
  m.func([I32, I64], [], [], [...at(7), get(1), O.i64_store(0x7ffffff0)], 'store8');
  m.func([I32], [I32], [], [...at(7), O.i32_load(0x7ffffff8)], 'load');
  const e = m.make(), b = new Uint8Array(e.mem.buffer);
  for (const x of [0, 1, 2, 255]) {
    traps(() => e.store(x), OUT);
    traps(() => e.store8(x, -1n), OUT);
    traps(() => e.load(x), OUT);
  }
  eq(b.every(x => x === 0), true, 'nothing was written');
}
done('memory');
