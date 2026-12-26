// Memories and tables whose addresses are i64. Each operation is there for a memory of either kind, and both give the same.
import { Mod, I32, I64, F32, F64, FUNCREF, EXTERNREF, i32, i64, get, set, tee, loop, brIf, callInd, inMem, sizeOf, growOf, initOf, copyOf, fillOf,
  tabGrow, tabSize, tabFill, tabCopy, tabInit } from './asm.js';
import { eq, traps, throws, done } from './lib.js';

const OUT = 'memory access out of bounds', TAB = 'table', PAGE = 65536, ADD64 = 0x7c, HIGH = [1n << 32n, (1n << 32n) + 64n, 1n << 63n, -1n, -4294967296n];
const n64 = t => (t === I64 ? 0x1122334455667788n : t === I32 ? 0x12345678 : 1.5);
const ops = [];
for (let op = 0x28; op <= 0x3e; op++) ops.push([op, [I32, I64, F32, F64, I32, I32, I32, I32, I64, I64, I64, I64, I64, I64, I32, I64, F32, F64, I32, I32, I64, I64, I64][op - 0x28], op >= 0x36]);

// loads and stores: memory 0 has 32 bits, 1 and 2 have 64; and one module whose first memory has 64, where the processor may find the bad accesses
for (const first of [false, true]) {
  const m = new Mod(), mems = first ? [0] : [0, 1, 2];
  if (!first) m.memory(1, 2, 'm0');
  m.memory(1, 2, first ? 'm0' : 'm1', true);
  if (!first) m.memory(2, 2, 'm2', true);
  for (const k of mems) {
    const wide = first || k > 0, A = wide ? I64 : I32, c = wide ? i64 : i32, add = wide ? ADD64 : 0x6a;
    for (const [op, t, st] of ops)
      for (const off of [0, 7]) {
        const at = inMem(k, op, 0, off), n = `${k}_${op}_${off}`;
        m.func(st ? [A, t] : [A], st ? [] : [t], [], st ? [get(0), get(1), at] : [get(0), at], `a${n}`);
        m.func(st ? [A, t] : [A], st ? [] : [t], [], [get(0), c(3), add, st ? get(1) : [], at], `s${n}`);     // the address is a sum
        m.func(st ? [t] : [], st ? [] : [t], [], [c(48), st ? get(0) : [], at], `c${n}`);                      // a number
        if (wide) m.func(st ? [I32, t] : [I32], st ? [] : [t], [], [get(0), 0xad, st ? get(1) : [], at], `x${n}`);  // made of an i32
      }
    if (wide)
      for (const [i, off] of [2n ** 32n - 1n, 2n ** 32n, 2n ** 32n + 8n, 2n ** 64n - 1n].entries()) {
        m.func([I64], [I32], [], [get(0), inMem(k, 0x28, 0, off)], `far${k}_${i}`);
        m.func([I64], [], [], [get(0), i32(1), inMem(k, 0x36, 0, off)], `farst${k}_${i}`);
      }
    if (wide) m.func([], [I32], [], [i64(2n ** 32n + 4n), inMem(k, 0x28)], `cfar${k}`);
    // an address in a local that is needed again as 64 bits, and one under a value
    if (wide) m.func([I64], [I64], [I64], [get(0), i64(1), ADD64, tee(1), get(1), inMem(k, 0x29), inMem(k, 0x37), get(1), get(0), ADD64], `keep${k}`);
    if (wide) m.func([I64, I32], [I64], [I64], [get(0), set(1 + 1), loop(undefined, get(2), get(2), inMem(k, 0x31), i64(1), ADD64, inMem(k, 0x3c), get(2), i64(1), ADD64, set(2),
      get(1), i32(1), 0x6b, tee(1), brIf(0)), get(2)], `bump${k}`);
  }
  const e = m.make();
  const b = mems.map(k => new Uint8Array(e['m' + k].buffer)), base = Uint8Array.from({ length: 256 }, (_, i) => i * 41 + 13);
  const want = {};
  for (const k of mems) {
    const wide = first || k > 0, a = x => (wide ? BigInt(x) : x), size = b[k].length;
    for (const [op, t, st] of ops)
      for (const off of [0, 7]) {
        const n = `${k}_${op}_${off}`, key = `${op}_${off}`, bytes = [4, 8, 4, 8, 1, 1, 2, 2, 1, 1, 2, 2, 4, 4, 4, 8, 4, 8, 1, 2, 1, 2, 4][op - 0x28], got = [];
        const run = (f, ...x) => { b[k].set(base); const r = f(...x); got.push(String(st ? b[k].slice(0, 80) : r)); };
        const v = st ? [n64(t)] : [];
        run(e['a' + n], a(30), ...v);
        run(e['s' + n], a(30), ...v);
        run(e['c' + n], ...v);
        eq(got.join(), want[key] ??= got.join(), `op ${n}`);
        if (wide) {
          run(e['x' + n], 30, ...v);
          eq(got[3], got[0], `op ${n} of an i32`);
        }
        const end = size - bytes - off;
        e['a' + n](a(end), ...v);
        traps(() => e['a' + n](a(end + 1), ...v), OUT, `op ${n} behind the end`);
        if (wide) {
          for (const x of HIGH) traps(() => e['a' + n](x, ...v), OUT, `op ${n} at ${x}`);
          for (const x of [-1n, 2n ** 32n - 3n]) traps(() => e['s' + n](x + (x < 0n ? -3n : 0n), ...v), OUT, `op ${n} of a sum at ${x}`);
          e['s' + n](-3n, ...v);                 // the sum is 0
          traps(() => e['x' + n](-1, ...v), OUT, `op ${n} at the last i32`);
        }
      }
    if (wide) {
      for (let i = 0; i < 4; i++) {
        traps(() => e[`far${k}_${i}`](0n), OUT);
        traps(() => e[`far${k}_${i}`](8n), OUT);
        traps(() => e[`farst${k}_${i}`](1n), OUT);
      }
      traps(() => e[`cfar${k}`](), OUT);
      eq(e[`keep${k}`](50n), 101n);
      b[k].fill(1, 0, 100);
      eq(e[`bump${k}`](10n, 50), 60n);
      eq(b[k].slice(0, 100).join(), Array.from({ length: 100 }, (_, i) => (i >= 10 && i < 60 ? 2 : 1)).join());
    }
  }
}

// vectors: whole ones, widened ones, one lane; the result is stored to be seen
if (WebAssembly.validate(Uint8Array.of(0, 0x61, 0x73, 0x6d, 1, 0, 0, 0, 1, 5, 1, 0x60, 0, 1, 0x7b, 3, 2, 1, 0, 10, 22, 1, 20, 0, 0xfd, 12, ...Array(16).fill(0), 0x0b))) {
  const m = new Mod(), V = 0x7b, all = [...Array(12).keys(), 84, 85, 86, 87, 88, 89, 90, 91, 92, 93];
  m.memory(1, 1, 'm0');
  m.memory(1, 1, 'm1', true);
  for (const k of [0, 1])
    for (const op of all) {
      const at = [get(0), 0xfd, op, 0x40, k, 3], lane = op >= 84 && op <= 91 ? 1 : [], v = [k ? i64(16) : i32(16), 0xfd, 0, 0x40, k, 0], A = k ? I64 : I32;
      if (op === 11 || (op >= 88 && op <= 91)) m.func([A], [], [], [get(0), v, at.slice(1), lane], `v${k}_${op}`);
      else m.func([A], [], [V], [get(0), lane === 1 ? v : [], at.slice(1), lane, set(1), k ? i64(64) : i32(64), get(1), 0xfd, 11, 0x40, k, 0], `v${k}_${op}`);
    }
  const e = m.make(), b = [0, 1].map(k => new Uint8Array(e['m' + k].buffer));
  for (const op of all) {
    for (const k of [0, 1]) {
      for (let i = 0; i < 128; i++) b[k][i] = i * 73 + 5;
      e[`v${k}_${op}`](k ? 90n : 90);
    }
    eq(b[1].slice(0, 128).join(), b[0].slice(0, 128).join(), `vector op ${op}`);
    for (const x of [BigInt(PAGE), ...HIGH]) traps(() => e[`v1_${op}`](x), OUT, `vector op ${op} at ${x}`);
  }
}

// sizes, whole areas, segments
{
  const m = new Mod();
  m.memory(1, 3, 'a');
  m.memory(1, 3, 'b', true);
  m.memory(1, 3, 'c', true);
  m.data(i64(5), 'placed', 1);
  const seg = m.data(undefined, 'segment');
  for (const k of [0, 1]) {
    const A = k ? I64 : I32;
    m.func([], [A], [], [sizeOf(k)], `size${k}`);
    m.func([A], [A], [], [get(0), growOf(k)], `grow${k}`);
    m.func([A, I32, A], [], [], [get(0), get(1), get(2), fillOf(k)], `fill${k}`);
    m.func([A, I32, I32], [], [], [get(0), get(1), get(2), initOf(k, seg)], `init${k}`);
  }
  m.func([I64, I64, I64], [], [], [get(0), get(1), get(2), copyOf(1, 2)], 'copy12');
  m.func([I64, I64, I64], [], [], [get(0), get(1), get(2), copyOf(1, 1)], 'copy11');
  m.func([I64, I32, I32], [], [], [get(0), get(1), get(2), copyOf(1, 0)], 'copy10');
  m.func([I32, I64, I32], [], [], [get(0), get(1), get(2), copyOf(0, 1)], 'copy01');
  m.func([I64], [I64], [], [get(0), growOf(1), sizeOf(1), 0x7e], 'both');
  const e = m.make(), text = (x, at, n) => String.fromCharCode(...new Uint8Array(e[x].buffer, at, n));
  eq(text('b', 5, 6), 'placed');
  eq(e.size0(), 1);
  eq(e.size1(), 1n);
  eq(e.grow1(1n), 1n);
  eq(e.grow0(1), 1);
  eq(e.size1(), 2n);
  for (const x of [2n, ...HIGH, 2n ** 32n - 1n]) eq(e.grow1(x), -1n, `grow by ${x}`);
  eq(e.grow0(5), -1);
  eq(e.grow1(0n), 2n);
  eq(e.both(1n), 6n);
  e.init1(20n, 0, 7);
  eq(text('b', 20, 7), 'segment');
  e.copy01(40, 20n, 7);
  eq(text('a', 40, 7), 'segment');
  e.copy10(60n, 40, 7);
  e.copy11(62n, 60n, 7n);
  eq(text('b', 60, 9), 'sesegment');
  e.copy12(60n, 0n, 9n);
  eq(text('b', 60, 9), '\0'.repeat(9));
  e.fill1(60n, 65, 3n);
  eq(text('b', 59, 5), '\0AAA\0');
  e.fill1(BigInt(3 * PAGE), 1, 0n);
  for (const x of HIGH) {
    traps(() => e.fill1(x, 0, 0n), OUT);
    traps(() => e.fill1(0n, 0, x), OUT);
    traps(() => e.init1(x, 0, 0), OUT);
    traps(() => e.copy12(x, 0n, 0n), OUT);
    traps(() => e.copy12(0n, x, 0n), OUT);
    traps(() => e.copy12(0n, 0n, x), OUT);
    traps(() => e.copy01(0, x, 0), OUT);
    traps(() => e.copy10(x, 0, 0), OUT);
  }
  eq(typeof e.b.grow(0n), 'bigint');
  throws(() => e.b.grow(0), TypeError);
}

// tables
{
  const m = new Mod(), t = m.type([], [I32]), f = [1, 2, 3].map(x => m.func([], [I32], [], [i32(x)]));
  m.table(FUNCREF, 4, 8, 'f', true);
  m.table(EXTERNREF, 2, 8, 'x', true);
  m.table(EXTERNREF, 2, 8, 'y');
  m.elemExprs(FUNCREF, f.map(i => [0xd2, i]), 0, i64(1));
  const seg = m.elemExprs(FUNCREF, f.map(i => [0xd2, i]));
  m.func([I64], [I32], [], [get(0), callInd(t)], 'call');
  m.func([], [I32], [], [i64(2), callInd(t)], 'call2');
  m.func([I64], [EXTERNREF], [], [get(0), 0x25, 1], 'get');
  m.func([I64, EXTERNREF], [], [], [get(0), get(1), 0x26, 1], 'set');
  m.func([EXTERNREF, I64], [I64], [], [get(0), get(1), tabGrow(1)], 'grow');
  m.func([], [I64], [], [tabSize(1)], 'size');
  m.func([I64, EXTERNREF, I64], [], [], [get(0), get(1), get(2), tabFill(1)], 'fill');
  m.func([I64, I64, I64], [], [], [get(0), get(1), get(2), tabCopy(1, 1)], 'copy');
  m.func([I32, I64, I32], [], [], [get(0), get(1), get(2), tabCopy(2, 1)], 'copyOut');
  m.func([I64, I32, I32], [], [], [get(0), get(1), get(2), tabInit(seg, 0)], 'init');
  const e = m.make();
  eq(e.call(1n), 1);
  eq(e.call(3n), 3);
  eq(e.call2(), 2);
  throws(() => e.call(0n), WebAssembly.RuntimeError);
  for (const x of [4n, 2n ** 32n + 1n, ...HIGH]) traps(() => e.call(x), TAB);
  e.set(1n, 'one');
  eq(e.get(1n), 'one');
  eq(e.grow('new', 2n), 2n);
  eq(e.size(), 4n);
  for (const x of [5n, ...HIGH]) eq(e.grow(null, x), -1n);
  eq(e.get(3n), 'new');
  e.fill(0n, 'f', 1n);
  e.copy(2n, 0n, 2n);
  e.copyOut(0, 2n, 2);
  eq([e.y.get(0), e.y.get(1)].join(), 'f,one');
  e.init(0n, 0, 3);
  eq(e.call(0n), 1);
  for (const x of HIGH) {
    traps(() => e.get(x), TAB);
    traps(() => e.set(x, 1), TAB);
    traps(() => e.fill(x, 1, 0n), TAB);
    traps(() => e.fill(0n, 1, x), TAB);
    traps(() => e.copy(x, 0n, 0n), TAB);
    traps(() => e.copy(0n, x, 0n), TAB);
    traps(() => e.copy(0n, 0n, x), TAB);
    traps(() => e.init(x, 0, 0), TAB);
  }
  eq(e.x.length, 4n);
  eq(e.x.get(1n), 'one');
  e.x.set(1n, 'uno');
  eq(e.get(1n), 'uno');
  eq(e.x.grow(1n, 'z'), 4n);
  eq(e.x.get(4n), 'z');
  throws(() => e.x.get(5n), RangeError);
  throws(() => e.x.get(1), TypeError);
  eq(e.y.length, 2);
}

// the objects, and what an import may be
{
  const mem = new WebAssembly.Memory({ address: 'i64', initial: 1n, maximum: 2n }), old = new WebAssembly.Memory({ address: 'i32', initial: 1, maximum: 2 });
  eq(mem.buffer.byteLength, PAGE);
  eq(mem.grow(1n), 1n);
  throws(() => mem.grow(1n), RangeError);
  eq(old.grow(1), 1);
  throws(() => new WebAssembly.Memory({ address: 'i64', initial: 1 }), TypeError);
  throws(() => new WebAssembly.Memory({ address: 'i64', initial: -1n }), TypeError);
  throws(() => new WebAssembly.Memory({ address: 'i8', initial: 1 }), TypeError);
  const tab = new WebAssembly.Table({ address: 'i64', element: 'externref', initial: 2n }, 'v');
  eq(tab.length, 2n);
  eq(tab.get(1n), 'v');
  const use = wide => {
    const m = new Mod();
    m.importMemory('e', 'm', 1, 2, wide);
    m.importTable('e', 't', EXTERNREF, 1, undefined, wide);
    m.func([], [wide ? I64 : I32], [], [sizeOf(0)], 'size');
    return m.module();
  };
  const t32 = new WebAssembly.Table({ element: 'externref', initial: 1 });
  eq(new WebAssembly.Instance(use(true), { e: { m: mem, t: tab } }).exports.size(), 2n);
  eq(new WebAssembly.Instance(use(false), { e: { m: old, t: t32 } }).exports.size(), 2);
  throws(() => new WebAssembly.Instance(use(true), { e: { m: old, t: tab } }), WebAssembly.LinkError);
  throws(() => new WebAssembly.Instance(use(false), { e: { m: mem, t: t32 } }), WebAssembly.LinkError);
  throws(() => new WebAssembly.Instance(use(true), { e: { m: mem, t: t32 } }), WebAssembly.LinkError);
  throws(() => new WebAssembly.Instance(use(false), { e: { m: old, t: tab } }), WebAssembly.LinkError);
}

// segments that do not fit, and types that are wrong
{
  for (const at of [BigInt(PAGE), 2n ** 32n, -1n]) {
    const m = new Mod();
    m.memory(1, 1, undefined, true);
    m.data(i64(at), 'x');
    throws(() => m.make(), WebAssembly.RuntimeError);
  }
  const bad = (code, params = []) => {
    const m = new Mod();
    m.memory(1, 1, undefined, true);
    m.table(FUNCREF, 1, 1, undefined, true);
    m.func(params, [], [], code);
    eq(WebAssembly.validate(m.bytes()), false);
  };
  bad([i32(0), inMem(0, 0x28), 0x1a]);
  bad([i32(0), i32(0), inMem(0, 0x36)]);
  bad([i32(1), growOf(0), 0x1a]);
  bad([sizeOf(0), 0x45, 0x1a]);
  bad([i64(0), i32(0), i32(0), fillOf(0)]);
  bad([i64(0), i64(0), i32(0), copyOf(0, 0)]);
  bad([i32(0), 0x25, 0, 0x1a]);
  const m = new Mod();
  m.memory(1);
  m.func([], [I32], [], [i32(0), 0x28, 0, 0x80, 0x80, 0x80, 0x80, 0x10]);
  eq(WebAssembly.validate(m.bytes()), false);       // an offset of 33 bits, for a memory of 32
}
done('memory64');
