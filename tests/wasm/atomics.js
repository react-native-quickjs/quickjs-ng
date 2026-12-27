// Shared memories and atomic operations, on one thread; threads.js has several.
import { Mod, I32, I64, SHARED, WIDE, MEMORY, i32, i64, get, atomic, fence, sizeOf, growOf, O, loop, brIf, tee, set } from './asm.js';
import { eq, same, ok, traps, throws, invalid, random, done } from './lib.js';

const PAGE = 65536, OUT = 'out of bounds', BAD = 'nalign';
const kinds = [[I32, 4], [I64, 8], [I32, 1], [I32, 2], [I64, 1], [I64, 2], [I64, 4]];
const ops = ['load', 'store', 'add', 'sub', 'and', 'or', 'xor', 'xchg', 'cmpxchg'];
const next = {
  add: (o, a) => o + a, sub: (o, a) => o - a, and: (o, a) => o & a, or: (o, a) => o | a, xor: (o, a) => o ^ a, xchg: (o, a) => a, store: (o, a) => a, load: o => o,
};
const rnd = random(77);
const some = () => [0n, 1n, -1n, 0x7fffffffn, 0x80n, 0x1122334455667788n, BigInt(rnd()), BigInt(rnd()) << 32n | BigInt(rnd())][rnd() & 7];

// every operation in every kind of memory: what it gives and what it leaves there
for (const how of [0, SHARED, WIDE, SHARED | WIDE])
  for (const mem of [0, 1]) {
    const m = new Mod(), A = how & WIDE ? I64 : I32, wide = how & WIDE;
    if (mem) m.memory(0, 0);
    m.memory(1, 3, 'mem', how);
    ops.forEach((name, g) => kinds.forEach(([t], k) => {
      const op = 0x10 + 7 * g + k, args = g === 0 ? 0 : g === 8 ? 2 : 1;
      for (const off of [0, 8])
        m.func([A, ...Array(args).fill(t)], g === 1 ? [] : [t], [], [...Array(args + 1).keys()].map(get).concat([atomic(op, off, mem)]), `${name}${k}_${off}`);
      m.func([], g === 1 ? [] : [t], [], [wide ? i64(16) : i32(16), Array(args).fill(t === I64 ? i64(1) : i32(1)), atomic(op, 0, mem)], `${name}${k}_c`);
    }));
    m.func([A, I32], [I32], [], [get(0), get(1), atomic(0, 4, mem)], 'notify');
    m.func([A, I32, I64], [I32], [], [get(0), get(1), get(2), atomic(1, 0, mem)], 'wait32');
    m.func([A, I64, I64], [I32], [], [get(0), get(1), get(2), atomic(2, 0, mem)], 'wait64');
    m.func([], [], [], fence, 'fence');
    const e = m.make(), at = x => (wide ? BigInt(x) : x), v = new DataView(e.mem.buffer), end = v.byteLength;
    ops.forEach((name, g) => kinds.forEach(([t, n], k) => {
      const bits = 8 * n, js = x => (t === I64 ? BigInt.asIntN(64, x) : Number(BigInt.asIntN(32, x))), what = `${name} ${k} memory ${mem} ${how}`;
      for (const off of [0, 8]) {
        const f = e[`${name}${k}_${off}`];
        for (let i = 0; i < 12; i++) {
          const old = some(), a = some(), x = some(), p = 24 + (rnd() % 4) * n, small = BigInt.asUintN(bits, old);
          v.setBigUint64(p + off - 8, 0x5555555555555555n, true);
          v.setBigUint64(p + off + 8, 0x5555555555555555n, true);
          v.setBigInt64(p + off, BigInt.asIntN(64, old), true);
          let got, want;
          if (g === 8) {
            const expected = i & 1 ? small : a;
            got = f(at(p), js(expected), js(x));
            want = BigInt.asUintN(bits, expected) === small ? BigInt.asUintN(bits, x) : small;
          } else {
            got = g === 0 ? f(at(p)) : f(at(p), js(a));
            want = BigInt.asUintN(bits, next[name](small, BigInt.asUintN(bits, a)));
          }
          eq(got, g === 1 ? undefined : js(small), what);
          eq(v.getBigUint64(p + off, true), BigInt.asUintN(64, (BigInt.asUintN(64, old) >> BigInt(bits) << BigInt(bits)) | want), `${what}, left`);
          eq(v.getBigUint64(p + off - 8, true), 0x5555555555555555n, `${what}, in front`);
          eq(v.getBigUint64(p + off + 8, true), 0x5555555555555555n, `${what}, behind`);
        }
        const args = Array(g === 0 ? 0 : g === 8 ? 2 : 1).fill(js(0n));
        f(at(end - n - off), ...args);
        for (const p of [end - off, end, 2 ** 31 & ~(n - 1), 2 ** 32 - 8, 2 ** 32 - n]) traps(() => f(at(p >>> 0), ...args), OUT, `${what} at ${p}`);
        if (wide) traps(() => f(2n ** 32n, ...args), OUT, what);
        for (let p = 1; p < n; p++) traps(() => f(at(p), ...args), BAD, `${what} at ${p}`);
      }
      e[`${name}${k}_c`]();
    }));
    e.fence();
    eq(e.notify(at(0), 1), 0);
    traps(() => e.notify(at(1), 1), BAD);
    traps(() => e.notify(at(end), 1), OUT);
    v.setBigInt64(0, 5n, true);
    if (how & SHARED) {
      // the main thread of qjs may not wait, so this can say so
      for (const [f, five, six] of [[e.wait32, 5, 6], [e.wait64, 5n, 6n]]) {
        let r;
        try {
          r = [f(at(0), six, 0n), f(at(0), five, 0n), f(at(0), five, 1000n)];
        } catch (x) {
          ok(x instanceof WebAssembly.RuntimeError && /cannot be called/.test(x.message), x);
          r = [1, 2, 2];
        }
        same(r, [1, 2, 2], 'wait');
        traps(() => f(at(2), six, 0n), BAD);
        traps(() => f(at(end), six, 0n), OUT);
      }
    } else {
      traps(() => e.wait32(at(0), 6, 0n));
      traps(() => e.wait64(at(0), 6n, 0n));
    }
  }

// a loop in which an atomic operation counts
{
  const m = new Mod();
  m.memory(1, 1, 'mem', SHARED);
  m.func([I32], [I32], [], [loop(undefined, i32(8), i32(3), atomic(0x1e), O.drop, get(0), i32(1), O.i32_sub, tee(0), brIf(0)), i32(8), atomic(0x10)], 'count');
  eq(m.make().count(10000), 30000);
}

// the memory object
{
  const memory = new WebAssembly.Memory({ initial: 1, maximum: 4, shared: true }), one = memory.buffer;
  ok(one instanceof SharedArrayBuffer);
  ok(Object.isFrozen(one));
  eq(one.byteLength, PAGE);
  ok(memory.buffer === one, 'one buffer as long as the size is the same');
  const a = new Int32Array(one);
  a[3] = 7;
  eq(memory.grow(2), 1);
  const two = memory.buffer;
  ok(two !== one);
  eq(one.byteLength, PAGE);
  eq(two.byteLength, 3 * PAGE);
  a[3]++;
  eq(new Int32Array(two)[3], 8);
  throws(() => memory.grow(2), RangeError);
  eq(memory.grow(0), 3);
  ok(memory.buffer === two, 'still the same size');
  eq(memory.buffer.byteLength, 3 * PAGE);
  throws(() => new WebAssembly.Memory({ initial: 1, shared: true }), TypeError);
  throws(() => new WebAssembly.Memory({ initial: 2, maximum: 1, shared: true }), RangeError);
  eq(new WebAssembly.Memory({ initial: 0, maximum: 0, shared: true }).buffer.byteLength, 0);
  ok(new WebAssembly.Memory({ initial: 0, maximum: 1, shared: false }).buffer instanceof ArrayBuffer);
}

// one memory in two instances: both see that it grows, and how far
{
  const user = min => {
    const m = new Mod();
    m.importMemory('m', 'mem', min, 5, SHARED);
    m.memory(1, 2);
    m.func([I32], [I32], [], [get(0), growOf(0)], 'grow');
    m.func([], [I32], [], [sizeOf(0)], 'size');
    m.func([I32], [I32], [], [get(0), O.i32_load()], 'load');
    m.func([I32, I32], [], [], [get(0), get(1), O.i32_store()], 'store');
    m.func([I32, I32], [I32], [], [get(0), growOf(0), O.drop, get(1), O.i32_load()], 'growLoad');
    return m;
  };
  const mem = new WebAssembly.Memory({ initial: 1, maximum: 5, shared: true });
  const a = user(1).make({ m: { mem } }), b = user(1).make({ m: { mem } });
  traps(() => b.load(PAGE), OUT);
  eq(a.grow(1), 1);
  eq(b.size(), 2);
  eq(mem.buffer.byteLength, 2 * PAGE);
  a.store(2 * PAGE - 4, 77);
  eq(b.load(2 * PAGE - 4), 77);
  traps(() => b.load(2 * PAGE - 3), OUT);
  eq(b.growLoad(1, 3 * PAGE - 4), 0);
  eq(a.size(), 3);
  eq(a.grow(3), -1);
  eq(mem.grow(0), 3);
  const link = (m, d) => () => m.make({ m: { mem: new WebAssembly.Memory(d) } });
  throws(link(user(1), { initial: 1, maximum: 5 }), WebAssembly.LinkError);
  throws(link(user(2), { initial: 1, maximum: 5, shared: true }), WebAssembly.LinkError);
  throws(link(user(1), { initial: 1, maximum: 6, shared: true }), WebAssembly.LinkError);
  const plain = new Mod();
  plain.importMemory('m', 'mem', 1, 5);
  throws(link(plain, { initial: 1, maximum: 5, shared: true }), WebAssembly.LinkError);
}

// what is not valid
{
  const f = (code, results = [], how = SHARED) => {
    const m = new Mod();
    m.memory(1, 1, undefined, how);
    m.func([], results, [], code);
    return m;
  };
  new WebAssembly.Module(f([i32(0), atomic(0x10)], [I32]).bytes());
  for (const align of [0, 1, 3]) invalid(f([i32(0), atomic(0x10, 0, 0, align)], [I32]), 'align');
  invalid(f([i64(0), atomic(0x10)], [I32]));
  invalid(f([i32(0), i64(0), atomic(0x1e)], [I32]));
  invalid(f([i32(0), atomic(0x04)], [I32]));
  invalid(f([i32(0), atomic(0x4f)], [I32]));
  invalid(f([0xfe, 3, 1]));
  const none = new Mod();
  none.func([], [I32], [], [i32(0), atomic(0x10)]);
  invalid(none, 'memory');
  const open = new Mod();
  open.memory(1, undefined, undefined, SHARED);
  invalid(open);
  // code that is never reached
  new WebAssembly.Module(f([O.unreachable, atomic(0x48), O.drop, atomic(1), O.drop, i32(0), i32(0), atomic(0x17), fence]).bytes());
}

done('atomics');
