// Several memories: each has its own size and contents, and one memory may stand under two numbers.
import { Mod, I32, I64, F32, F64, i32, i64, get, set, tee, block, loop, brIf, inMem, sizeOf, growOf, initOf, copyOf, fillOf } from './asm.js';
import { eq, same, ok, traps, throws, done } from './lib.js';

const OUT = 'memory access out of bounds', PAGE = 65536, ADD = 0x6a;
// opcode, type, bytes, what DataView calls it, whether it is a store
const ops = [
  [0x28, I32, 4, 'Int32'], [0x29, I64, 8, 'BigInt64'], [0x2a, F32, 4, 'Float32'], [0x2b, F64, 8, 'Float64'],
  [0x2c, I32, 1, 'Int8'], [0x2d, I32, 1, 'Uint8'], [0x2e, I32, 2, 'Int16'], [0x2f, I32, 2, 'Uint16'],
  [0x30, I64, 1, 'Int8'], [0x31, I64, 1, 'Uint8'], [0x32, I64, 2, 'Int16'], [0x33, I64, 2, 'Uint16'], [0x34, I64, 4, 'Int32'], [0x35, I64, 4, 'Uint32'],
  [0x36, I32, 4, 'Int32', 1], [0x37, I64, 8, 'BigInt64', 1], [0x38, F32, 4, 'Float32', 1], [0x39, F64, 8, 'Float64', 1],
  [0x3a, I32, 1, 'Int8', 1], [0x3b, I32, 2, 'Int16', 1], [0x3c, I64, 1, 'Int8', 1], [0x3d, I64, 2, 'Int16', 1], [0x3e, I64, 4, 'Int32', 1],
];

// every load and store, at the address and at an offset, and at both ends
{
  const m = new Mod();
  m.memory(1, 1, 'm0');
  m.memory(2, 3, 'm1');
  for (const [op, t, n, , st] of ops)
    for (const off of [0, 5]) {
      const at = inMem(1, op, 0, off);
      if (st) m.func([I32, t], [], [], [get(0), get(1), at], `f${op}_${off}`);
      else m.func([I32], [t], [], [get(0), at], `f${op}_${off}`);
      // the address is a sum, or a number
      if (!st) m.func([I32], [t], [], [get(0), i32(3), ADD, at], `s${op}_${off}`);
      if (!st) m.func([], [t], [], [i32(40), at], `c${op}_${off}`);
    }
  const e = m.make(), a = new Uint8Array(e.m0.buffer), b = new Uint8Array(e.m1.buffer), v = new DataView(e.m1.buffer);
  a.fill(0xee);
  for (let i = 0; i < 128; i++) b[i] = i * 37 + 11;
  const big = (t, x) => (t === I64 ? BigInt(x) : x);
  for (const [op, t, n, name, st] of ops)
    for (const off of [0, 5]) {
      const f = e[`f${op}_${off}`], end = 2 * PAGE - n - off;
      if (st) {
        const x = t === I64 ? -0x123456789abcdefn : t === I32 ? -0x1234567 : 1.5;
        f(64, x);
        const got = v['get' + name](64 + off, true);
        eq(got, name === 'BigInt64' ? x : t === I64 ? Number(BigInt.asIntN(8 * n, x)) : t === I32 ? Number(BigInt.asIntN(8 * n, BigInt(x))) : x, `store ${op}`);
        f(end, x);
        eq(v['get' + name](end + off, true), got, `store ${op} at the end`);
        traps(() => f(end + 1, x), OUT, `store ${op} behind the end`);
        traps(() => f(-1, x), OUT, `store ${op} at the last address`);
      } else {
        const want = i => big(t, v['get' + name](i, true));
        eq(f(16), want(16 + off), `load ${op}`);
        eq(e[`s${op}_${off}`](16), want(19 + off), `load ${op} from a sum`);
        eq(e[`c${op}_${off}`](), want(40 + off), `load ${op} from a number`);
        eq(f(end), want(end + off), `load ${op} at the end`);
        traps(() => f(end + 1), OUT, `load ${op} behind the end`);
        traps(() => f(-1), OUT, `load ${op} at the last address`);
      }
    }
  ok(a.every(x => x === 0xee), 'the other memory stays as it is');
}

// size, grow, fill, copy between memories, segments
{
  const m = new Mod();
  m.memory(1, 1, 'm0');
  m.memory(1, 4, 'm1');
  m.memory(0, undefined, 'm2');
  m.data(i32(8), 'first');
  m.data(i32(8), 'second', 1);
  const seg = m.data(undefined, [1, 2, 3, 4, 5]), three = [get(0), get(1), get(2)];
  for (const i of [0, 1, 2]) {
    m.func([], [I32], [], [sizeOf(i)], 'size' + i);
    m.func([I32], [I32], [], [get(0), growOf(i)], 'grow' + i);
    m.func([I32, I32, I32], [], [], [three, fillOf(i)], 'fill' + i);
    m.func([I32, I32, I32], [], [], [three, initOf(i, seg)], 'init' + i);
    for (const j of [0, 1, 2]) m.func([I32, I32, I32], [], [], [three, copyOf(i, j)], `copy${i}${j}`);
  }
  // the size is asked again after it changed
  m.func([I32], [I32], [], [sizeOf(1), get(0), growOf(1), ADD, sizeOf(1), ADD], 'both');
  const e = m.make(), at = (x, i, n) => [...new Uint8Array(x.buffer).subarray(i, i + n)];
  same(at(e.m0, 8, 6), [...'first\0'].map(c => c.charCodeAt()), 'data for memory 0');
  same(at(e.m1, 8, 6), [...'second'].map(c => c.charCodeAt()), 'data for memory 1');
  same([e.size0(), e.size1(), e.size2()], [1, 1, 0], 'sizes');
  eq(e.grow0(1), -1, 'memory 0 is as large as it may be');
  eq(e.both(1), 1 + 1 + 2, 'sizes around a change');
  eq(e.grow2(1), 0, 'an empty memory grows');
  same([e.size0(), e.size1(), e.size2()], [1, 2, 1], 'each grows for itself');
  eq(e.m1.grow(1), 2, 'from JavaScript');
  eq(e.size1(), 3, 'which the code sees');
  e.fill1(100, 7, 4);
  e.copy01(50, 99, 6);
  same(at(e.m0, 50, 6), [0, 7, 7, 7, 7, 0], 'copy from 1 to 0');
  e.init2(3, 1, 3);
  same(at(e.m2, 2, 5), [0, 2, 3, 4, 0], 'init of memory 2');
  e.copy12(3 * PAGE - 3, 3, 3);
  same(at(e.m1, 3 * PAGE - 4, 4), [0, 2, 3, 4], 'copy to the end of the larger one');
  e.copy11(10, 8, 6);
  same(at(e.m1, 8, 8), [...'sesecond'].map(c => c.charCodeAt()), 'copy inside of one, upwards');
  traps(() => e.copy01(PAGE - 2, 0, 3), OUT, 'the end of the memory it goes to');
  traps(() => e.copy10(0, PAGE - 2, 3), OUT, 'the end of the memory it comes from');
  traps(() => e.fill2(PAGE - 1, 0, 2), OUT);
  traps(() => e.init0(PAGE - 1, 0, 2), OUT);
  traps(() => e.init1(0, 4, 2), OUT, 'the end of the segment');
  // an active segment that does not fit
  const n = new Mod();
  n.memory(2);
  n.memory(1);
  n.data(i32(PAGE - 1), 'xy', 1);
  throws(() => n.make(), WebAssembly.RuntimeError, 'data segment 0');
}

// imports are checked one by one, and a memory can be there twice
{
  const M = (initial, maximum) => new WebAssembly.Memory({ initial, maximum }), one = M(1, 4), two = M(1, 4), m = new Mod();
  m.importMemory('e', 'a', 1, 4);
  m.importMemory('e', 'b', 1, 4);
  m.export('x', 2, 0);
  m.export('y', 2, 1);
  const L = i => inMem(i, 0x28), S = i => inMem(i, 0x36);
  // writes through one number and reads through the other
  m.func([I32, I32], [I32], [I32], [get(0), L(0), set(2), get(0), get(1), S(1), get(0), L(0), get(2), ADD], 'through');
  m.func([I32], [I32], [], [get(0), growOf(1), sizeOf(0), ADD], 'grow');
  m.func([I32], [I32], [I32], [
    loop(undefined, get(1), get(1), get(0), S(0), get(1), L(1), ADD, set(1), get(1), i32(1000), 0x48, brIf(0)), get(1)], 'walk');
  let e = m.make({ e: { a: one, b: two } });
  ok(e.x === one && e.y === two, 'what is exported is what came');
  eq(e.through(4, 9), 0, 'two memories');
  eq(new Int32Array(two.buffer)[1], 9);
  eq(e.grow(1), 1 + 1);
  e = m.make({ e: { a: one, b: one } });
  eq(e.through(4, 9), 9, 'one memory with two numbers');
  eq(e.through(4, 5), 14);
  eq(e.walk(8), 1000, 'in a loop');
  eq(e.grow(2), 1 + 3, 'a change of its size is seen under both');
  eq(e.through(3 * PAGE - 4, 1), 1);
  throws(() => m.make({ e: { a: one, b: M(1, 5) } }), WebAssembly.LinkError, 'maximum');
  throws(() => m.make({ e: { a: one, b: {} } }), WebAssembly.LinkError, 'Memory');
}

// random accesses, compared with a model. Memory 2 and 3 are the same one.
{
  let s = 12345;
  const rnd = n => { s = (Math.imul(s, 1103515245) + 12345) >>> 0; return (s >>> 8) % n; };
  for (let round = 0; round < 60; round++) {
    const m = new Mod(), shared = new WebAssembly.Memory({ initial: 1 }), steps = [], model = [0, 1, 2].map(() => new DataView(new ArrayBuffer(PAGE)));
    for (const k of [0, 1]) m.importMemory('e', 'm' + k, 1);
    m.importMemory('e', 's', 1);
    m.importMemory('e', 's', 1);
    for (let i = 0; i < 24; i++) steps.push([rnd(4), rnd(4), rnd(200), rnd(200), 1 << rnd(4), rnd(3)]);
    const L = { 1: 0x2d, 2: 0x2f, 4: 0x28 }, S = { 1: 0x3a, 2: 0x3b, 4: 0x36 };
    const code = steps.map(([to, from, d, f, n, how]) =>
      n === 8 ? [get(0), i32(d), ADD, get(0), inMem(from, 0x29, 0, f), i64(how + 1), 0x7c, inMem(to, 0x37)]
              : [get(0), get(0), inMem(from, L[n], 0, f), get(0), ADD, inMem(to, S[n], 0, d)]);
    m.func([I32], [], [], [loop(undefined, code, get(0), i32(1), ADD, tee(0), i32(50), 0x48, brIf(0))], 'run');
    const mems = [new WebAssembly.Memory({ initial: 1 }), new WebAssembly.Memory({ initial: 1 }), shared];
    m.make({ e: { m0: mems[0], m1: mems[1], s: shared } }).run(0);
    for (let x = 0; x < 50; x++)
      for (const [to, from, d, f, n, how] of steps) {
        const a = model[Math.min(to, 2)], b = model[Math.min(from, 2)];
        if (n === 8) a.setBigUint64(x + d, BigInt.asUintN(64, b.getBigUint64(x + f, true) + BigInt(how + 1)), true);
        else if (n === 4) a.setUint32(x + d, b.getUint32(x + f, true) + x, true);
        else if (n === 2) a.setUint16(x + d, b.getUint16(x + f, true) + x, true);
        else a.setUint8(x + d, b.getUint8(x + f) + x);
      }
    for (const k of [0, 1, 2]) same(new Uint8Array(mems[k].buffer, 0, 300), new Uint8Array(model[k].buffer, 0, 300), `round ${round}, memory ${k}`);
  }
}

// vectors: the kinds of access there are, in memory 1
{
  const m = new Mod(), at = (op, align, ...lane) => [0xfd, op, 0x40 | align, 1, 3, lane];
  m.memory(1);
  m.memory(1, 1, 'mem');
  const wide = [[0, 16], [1, 8], [2, 8], [3, 8], [4, 8], [5, 8], [6, 8], [7, 1], [8, 2], [9, 4], [10, 8], [92, 4], [93, 8]];
  for (const [op] of wide) m.func([I32], [], [], [i32(1000), get(0), at(op, 0), at(11, 0)], 'l' + op);
  for (let k = 0; k < 4; k++) {
    m.func([I32], [], [], [i32(1000), get(0), i32(64), at(0, 0), at(84 + k, 0, 1), at(11, 0)], 'll' + k);
    m.func([I32], [], [], [get(0), i32(64), at(0, 0), at(88 + k, 0, 1)], 'sl' + k);
  }
  let e = null;
  try { e = m.make(); } catch (x) { if (!(x instanceof WebAssembly.CompileError) || WebAssembly.validate(new Uint8Array([0, 97, 115, 109, 1, 0, 0, 0, 1, 4, 1, 0x60, 0, 0, 3, 2, 1, 0, 10, 23, 1, 21, 0, 0xfd, 12, ...Array(16).fill(0), 26, 11]))) throw x; }
  if (e) {
    const b = new Uint8Array(e.mem.buffer), got = () => [...b.subarray(1003, 1019)];
    for (let i = 0; i < 256; i++) b[i] = i * 29 + 7;
    const src = (i, n) => [...b.subarray(i + 3, i + 3 + n)], fill = (v, n) => [...v, ...Array(16 - v.length).fill(n)];
    for (const [op, n] of wide) {
      e['l' + op](32);
      const v = src(32, n), w = op < 7 ? [1, 1, 2, 2, 4, 4][op - 1] : 0;
      let want = op === 0 ? v : op >= 92 ? fill(v, 0) : op >= 7 ? Array.from({ length: 16 }, (_, i) => v[i % n]) : [];
      for (let i = 0; op > 0 && op < 7 && i < 8; i += w) want.push(...v.slice(i, i + w), ...Array(w).fill(op & 1 && v[i + w - 1] > 127 ? 255 : 0));
      same(got(), want, 'vector load ' + op);
      traps(() => e['l' + op](PAGE - n - 2), OUT, 'vector load ' + op);
    }
    for (let k = 0; k < 4; k++) {
      const n = 1 << k, want = src(64, 16);
      e['ll' + k](32);
      src(32, n).forEach((x, i) => { want[n + i] = x; });
      same(got(), want, 'lane load ' + n);
      e['sl' + k](500);
      same(src(500, n), src(64 + n, n), 'lane store ' + n);
      traps(() => e['sl' + k](PAGE - n - 2), OUT, 'lane store ' + n);
    }
  }
}

// what a function that is only checked says
{
  const bad = f => { const m = new Mod(); m.memory(1); m.memory(1); f(m); throws(() => new WebAssembly.Module(m.bytes()), WebAssembly.CompileError, 'memor'); };
  bad(m => m.func([], [I32], [], [i32(0), inMem(2, 0x28)]));
  bad(m => m.func([], [I32], [], [sizeOf(2)]));
  bad(m => m.func([], [], [], [i32(0), i32(0), i32(0), copyOf(1, 2)]));
  bad(m => m.data(i32(0), 'x', 2));
  bad(m => m.export('m', 2, 2));
}
done('memories');
