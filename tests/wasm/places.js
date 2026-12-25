// Where compiled code keeps values, and what it folds into one instruction: values that live across calls, loops with many ways through them,
// addresses with something added or shifted, bits compared with 0.
import { Mod, O, I32, I64, F32, F64, i32, i64, f64, get, set, tee, loop, block, iff, br, brIf, brTable, call, memGrow } from './asm.js';
import { eq, traps, random, done } from './lib.js';

const OUT = 'memory access out of bounds', PAGE = 65536;

// an address with a constant added wraps around at 2^32, whatever the constant
{
  const m = new Mod(), adds = [-1, -4, -8, -100, -4096, -65536, -65537, -0x80000000, 4, 65532, 0x7fffffff], offs = [0, 4, 65532];
  m.memory(1, 1, 'mem');
  adds.forEach((c, i) => offs.forEach((o, k) => {
    const at = [get(0), i32(c), O.i32_add];
    m.func([I32], [I32], [], [at, O.i32_load(o)], `l${i}_${k}`);
    m.func([I32], [I64], [], [at, O.i64_load(o)], `q${i}_${k}`);
    m.func([I32], [F64], [], [f64(1), at, O.f64_load(o), O.f64_add], `f${i}_${k}`);
    m.func([I32, I32], [], [], [at, get(1), O.i32_store(o)], `s${i}_${k}`);
    m.func([I32, I32], [], [], [at, at, O.i32_load(o), get(1), O.i32_add, O.i32_store(o)], `a${i}_${k}`);
  }));
  const e = m.make(), v = new DataView(e.mem.buffer), next = random(5);
  for (let i = 0; i < PAGE; i += 4) v.setUint32(i, next(), true);
  adds.forEach((c, i) => offs.forEach((o, k) => {
    const xs = [0, 1, 3, 4, 7, 8, 99, 100, 101, 4095, 4096, 65535, 65536, 65537, 65540, 131068, 131072, 0x7fffffff, 0x80000000, 0x80000001, 0x80000004, 0xffffffff, -c, -c + 1, -c - 1, -c + 65532, -c + 65533];
    for (const x of xs) {
      const at = ((x + c) >>> 0) + o, what = `${x} + ${c}, offset ${o}`, n = `${i}_${k}`;
      if (at + 4 <= PAGE) {
        eq(e[`l${n}`](x), v.getInt32(at, true), what);
        const old = v.getInt32(at, true);
        e[`s${n}`](x, 77);
        eq(v.getInt32(at, true), 77, what);
        e[`a${n}`](x, -78);
        eq(v.getInt32(at, true), -1, what);
        v.setInt32(at, old, true);
      } else {
        const head = v.getBigInt64(0, true), tail = v.getBigInt64(PAGE - 8, true);
        traps(() => e[`l${n}`](x), OUT, what);
        traps(() => e[`s${n}`](x, 1), OUT, what);
        traps(() => e[`a${n}`](x, 1), OUT, what);
        eq(v.getBigInt64(0, true), head, what);
        eq(v.getBigInt64(PAGE - 8, true), tail, what);
      }
      if (at + 8 <= PAGE) {
        eq(e[`q${n}`](x), v.getBigInt64(at, true), what);
        eq(Object.is(e[`f${n}`](x), 1 + v.getFloat64(at, true)), true, what);
      } else {
        traps(() => e[`q${n}`](x), OUT, what);
        traps(() => e[`f${n}`](x), OUT, what);
      }
    }
  }));
}

// a shifted index
{
  const m = new Mod(), masks = [0xff, 0xffff, 0x1fffffff, 0x3fffffff, 0x7fffffff, -1];
  m.memory(4, 4, 'mem');
  masks.forEach((k, i) => [1, 2, 3].forEach(s => {
    const at = [get(0), i32(k), O.i32_and, i32(s), O.i32_shl];
    m.func([I32], [I32], [], [at, O.i32_load(8)], `l${i}_${s}`);
    m.func([I32], [I64], [], [at, O.i64_load(0)], `q${i}_${s}`);
    m.func([I32], [I32], [], [i32(5), at, O.i32_load(4), O.i32_sub], `d${i}_${s}`);
    m.func([I32, I32], [], [], [at, at, O.i32_load(4), get(1), O.i32_xor, O.i32_store(4)], `x${i}_${s}`);
    m.func([I32], [I32], [], [at, O.i32_load8_u(1)], `b${i}_${s}`);
  }));
  const e = m.make(), size = 4 * PAGE, v = new DataView(e.mem.buffer), next = random(9);
  for (let i = 0; i < size; i += 4) v.setUint32(i, next(), true);
  masks.forEach((k, i) => [1, 2, 3].forEach(s => {
    for (const x of [0, 1, 2, 255, 256, 65535, 65536, 0x1fffffff, 0x20000000, 0x20000001, 0x40000002, 0x7fffffff, 0x80000003, 0xffffffff, next(), next()]) {
      const at = ((x & k) << s) >>> 0, n = `${i}_${s}`, what = `(${x} & ${k}) << ${s}`;
      if (at + 12 <= size) {
        eq(e[`l${n}`](x), v.getInt32(at + 8, true), what);
        eq(e[`q${n}`](x), v.getBigInt64(at, true), what);
        eq(e[`d${n}`](x), (5 - v.getInt32(at + 4, true)) | 0, what);
        eq(e[`b${n}`](x), v.getUint8(at + 1), what);
        const old = v.getInt32(at + 4, true);
        e[`x${n}`](x, 12345);
        eq(v.getInt32(at + 4, true), old ^ 12345, what);
      } else {
        traps(() => e[`l${n}`](x), OUT, what);
        traps(() => e[`x${n}`](x, 1), OUT, what);
      }
    }
  }));
}

// some bits compared with 0
{
  const cmps = { eq: (a, b) => a === b, ne: (a, b) => a !== b, lt_s: (a, b) => a < b, gt_s: (a, b) => a > b, le_s: (a, b) => a <= b, ge_s: (a, b) => a >= b };
  const uns = { lt_u: () => false, gt_u: a => a !== 0, le_u: a => a === 0, ge_u: () => true }, m = new Mod(), masks = [1, 0x7f, 0x80, 0xff, 0x100, 0x7fffffff, -1, -128, -0x80000000];
  const names = [...Object.keys(cmps), ...Object.keys(uns)];
  for (const c of names)
    masks.forEach((k, i) => {
      m.func([I32], [I32], [], [get(0), i32(k), O.i32_and, i32(0), O[`i32_${c}`], iff(I32, [i32(7)], [i32(9)])], `b${c}${i}`);
      m.func([I32, I32, I32], [I32], [], [get(1), get(2), get(0), i32(k), O.i32_and, i32(0), O[`i32_${c}`], O.select], `s${c}${i}`);
      m.func([I64], [I32], [], [get(0), i64(BigInt(k)), O.i64_and, i64(0n), O[`i64_${c}`]], `w${c}${i}`);
    });
  for (const c of names) m.func([I32, I32], [I32], [], [get(0), get(1), O.i32_and, i32(0), O[`i32_${c}`], iff(I32, [i32(7)], [i32(9)])], `r${c}`);
  const e = m.make();
  for (const c of names)
    masks.forEach((k, i) => {
      for (const x of [0, 1, 2, 0x7f, 0x80, 0x100, 0x180, -1, -0x80000000, 0x7fffffff]) {
        const yes = (cmps[c] ?? uns[c])(x & k, 0), wide = BigInt.asIntN(64, BigInt(x) & BigInt(k));
        eq(e[`b${c}${i}`](x), yes ? 7 : 9, `${x} & ${k} ${c} 0`);
        eq(e[`s${c}${i}`](x, 3, 4), yes ? 3 : 4, `${x} & ${k} ${c} 0, select`);
        eq(e[`w${c}${i}`](BigInt(x)), +(cmps[c] ?? uns[c])(c.endsWith('u') ? Number(wide) : wide, c.endsWith('u') ? 0 : 0n), `${x} & ${k} ${c} 0, 64 bits`);
        eq(e[`r${c}`](x, k), yes ? 7 : 9, `${x} & ${k} ${c} 0, registers`);
      }
    });
}

// many values in use across calls that are made always, seldom and never, in a loop with many ways through it
{
  const N = 14, m = new Mod(), I = i => 3 + i, L = 3 + N, D = 3 + N + 4, ways = 24;
  // takes all registers for itself
  const busy = m.func([I32, F64], [I32], [I32, I32, I32, I32, I32, I32, I32, I32, I32, I32, I32, I32, F64, F64, F64, F64], [
    Array.from({ length: 12 }, (_, i) => [get(i ? i + 1 : 0), i32(i + 3), O.i32_mul, i32(i), O.i32_xor, set(i + 2)]),
    Array.from({ length: 4 }, (_, i) => [get(1), f64(i + 1), O.f64_add, set(i + 14)]),
    Array.from({ length: 11 }, (_, i) => [get(i + 2), get(i + 3), O.i32_add, set(i + 3)]),
    get(13), get(14), get(15), O.f64_add, get(16), O.f64_add, get(17), O.f64_add, O.i32_trunc_f64_s, O.i32_add]);
  const step = (w, i, j, k) => [get(I(i)), get(I(j)), [O.i32_add, O.i32_xor, O.i32_sub, O.i32_mul][w & 3], i32(w * 7 + 1), O.i32_add, set(I(k)),
    w % 5 === 0 ? [get(I(k)), get(I(j)), get(D), call(busy), O.i32_add, set(I(k))] : [],
    w % 7 === 3 ? [get(L + (w & 3)), get(I(k)), O.i64_extend_i32_s, O.i64_add, set(L + (w & 3))] : [],
    w % 6 === 1 ? [get(D + (w & 3)), f64(0.5), O.f64_add, set(D + (w & 3))] : []];
  const plan = Array.from({ length: ways }, (_, w) => [w % N, (w * 5 + 3) % N, (w * 3 + 1) % N]);
  let body = [get(2), i32(ways), O.i32_rem_u, brTable(Array.from({ length: ways - 1 }, (_, i) => i), ways - 1)];
  for (let w = 0; w < ways; w++) body = [block(undefined, body), step(w, ...plan[w]), br(ways - 1 - w)];
  m.func([I32, I32], [F64], [I32, ...Array(N).fill(I32), I64, I64, I64, I64, F64, F64, F64, F64], [
    Array.from({ length: N }, (_, i) => [get(1), i32(i * 11 + 1), O.i32_mul, set(I(i))]),
    get(1), set(2),
    loop(undefined, block(undefined, body),
      get(2), i32(1103515245), O.i32_mul, i32(12345), O.i32_add, tee(2), i32(16), O.i32_shr_u, set(2),
      get(0), i32(1), O.i32_sub, tee(0), brIf(0)),
    f64(0), Array.from({ length: N }, (_, i) => [get(I(i)), O.f64_convert_i32_s, O.f64_add]),
    Array.from({ length: 4 }, (_, i) => [get(L + i), O.f64_convert_i64_s, O.f64_add, get(D + i), O.f64_add])], 'run');
  const f = (a, b) => {
    const r = [];
    for (let i = 0; i < 12; i++) r[i] = Math.imul(i ? r[i - 1] : a, i + 3) ^ i;
    for (let i = 0; i < 11; i++) r[i + 1] = (r[i] + r[i + 1]) | 0;
    return (r[11] + Math.trunc(b * 4 + 10)) | 0;
  };
  const model = (n, seed) => {
    const v = Array.from({ length: N }, (_, i) => Math.imul(seed, i * 11 + 1)), l = [0n, 0n, 0n, 0n], d = [0, 0, 0, 0];
    let s = seed;
    do {
      const w = (s >>> 0) % ways, [i, j, k] = plan[w], a = v[i], b = v[j];
      v[k] = ([(a + b) | 0, a ^ b, (a - b) | 0, Math.imul(a, b)][w & 3] + w * 7 + 1) | 0;
      if (w % 5 === 0) v[k] = (v[k] + f(v[j], d[0])) | 0;
      if (w % 7 === 3) l[w & 3] += BigInt(v[k]);
      if (w % 6 === 1) d[w & 3] += 0.5;
      s = (Math.imul(s, 1103515245) + 12345) >>> 16;
    } while (--n);
    let sum = 0;
    for (const x of v) sum += x;
    for (let i = 0; i < 4; i++) sum = sum + Number(l[i]) + d[i];
    return sum;
  };
  const e = m.make();
  for (const n of [1, 2, 10, 1000]) for (const seed of [1, 7, 12345, -99]) eq(e.run(n, seed), model(n, seed), `${n} turns from ${seed}`);
}

// a store across the end or the start of the memory writes nothing, also when the processor would write the part that is inside
{
  const kinds = [['i32_store16', 2, I32, 0x7777], ['i32_store', 4, I32, 0x77777777], ['i64_store32', 4, I64, 0x7777777777777777n], ['i64_store', 8, I64, 0x7777777777777777n], ['f32_store', 4, F32, 1.5], ['f64_store', 8, F64, 1.5]];
  const m = new Mod(), offs = [0, 1, 6, 255, 4090, 4097, 40000];
  m.memory(1, 3, 'mem');
  m.func([], [I32], [], [i32(1), memGrow], 'grow');
  for (const [op, size, t] of kinds) offs.forEach((o, k) => {
    m.func([I32, t], [], [], [get(0), get(1), O[op](o)], `${op}_${k}`);
    m.func([I32, t], [], [], [get(0), i32(-3), O.i32_add, get(1), O[op](o)], `${op}_m${k}`);
    // the first store shows that a part of the second one is inside
    m.func([I32, t], [], [], [get(0), i32(0), O.i32_store8(o), get(0), get(1), O[op](o)], `${op}_b${k}`);
    // until it traps
    m.func([I32, t], [], [], [loop(undefined, [get(0), get(1), O[op](o), get(0), i32(size), O.i32_add, set(0), br(0)])], `${op}_l${k}`);
  });
  const e = m.make();
  for (let pages = 1; pages <= 2; pages++) {
    const end = pages * PAGE, b = new Uint8Array(e.mem.buffer);
    for (const [op, size, , val] of kinds) offs.forEach((o, k) => {
      for (let part = 1; part <= size; part++) {
        // `part` bytes are outside
        const x = end - size + part - o, what = `${op} at ${x} + ${o}, ${part} outside of ${pages} pages`;
        b.fill(0x55, end - 16);
        traps(() => e[`${op}_${k}`](x, val), OUT, what);
        traps(() => e[`${op}_m${k}`](x + 3, val), OUT, what);
        eq(b.subarray(end - 16).every(v => v === 0x55), true, what);
        if (part < size) {
          traps(() => e[`${op}_b${k}`](x, val), OUT, what);
          b[x + o] = 0x55;
          eq(b.subarray(end - 16).every(v => v === 0x55), true, what);
        }
        // the turns before the last one write
        traps(() => e[`${op}_l${k}`](x - 2 * size, val), OUT, what);
        for (let i = end - 16; i < end; i++) eq(b[i] === 0x55, i < x + o - 2 * size || i >= x + o, what);
      }
      b.fill(0x55, 0, 16);
      for (let x = 0; x < 3 && o === 0; x++) {
        traps(() => e[`${op}_m${k}`](x, val), OUT, `${op} at ${x} - 3`);
        eq(b.subarray(0, 16).every(v => v === 0x55), true, `${op} at ${x} - 3`);
      }
      // the last place that is inside
      b.fill(0x55, end - 16);
      e[`${op}_${k}`](end - size - o, val);
      eq(b.subarray(end - 16, end - size).every(v => v === 0x55) && b.subarray(end - size).every(v => v !== 0x55), true, op);
    });
    eq(e.grow(), pages);
  }
}

// what is known about the size of a memory after it has grown: in the function that did it, behind calls, and with another instance's memory
{
  const m = new Mod();
  m.memory(0, 40, 'mem');
  const grow = m.func([I32], [I32], [], [get(0), memGrow], 'grow');
  const at = m.func([I32], [I32], [], [get(0), O.i32_load(0)], 'at');
  m.func([I32, I32], [I32], [], [get(0), memGrow, O.drop, get(1), O.i32_load(0)], 'grow_at');
  m.func([I32, I32], [I32], [], [get(0), call(grow), O.drop, get(1), O.i32_load(5000)], 'call_at');
  m.func([I32, I32], [I32], [], [get(1), call(at), O.drop, get(0), memGrow, O.drop, get(1), O.i32_load(4)], 'at_grow_at');
  const u = new Mod(), oat = u.importFunc('o', 'at', [I32], [I32]);
  u.memory(1, 1, 'mem');
  u.func([I32, I32], [I32], [], [get(0), call(oat), get(1), O.i32_load(0), O.i32_add], 'both');
  const e = m.make(), other = u.make({ o: { at: e.at } });
  traps(() => e.at(0), OUT);
  for (const x of [0, -1, -4, 65532]) traps(() => e.call_at(0, x), OUT, `${x} without pages`);
  eq(e.grow_at(1, 65532), 0);
  traps(() => e.at(65533), OUT);
  for (const x of [61440, 61441, 65531, 65532]) eq(e.at(x), 0, x);
  eq(e.call_at(1, 131072 - 5004), 0);
  traps(() => e.call_at(0, 131072 - 5003), OUT);
  new DataView(e.mem.buffer).setInt32(131068, 41, true);
  new DataView(other.mem.buffer).setInt32(65532, 1, true);
  eq(other.both(131068, 65532), 42);
  traps(() => other.both(131069, 0), OUT);
  traps(() => other.both(0, 65533), OUT);
  traps(() => other.both(0, 131068), OUT);
}

// a counted loop whose checks can be made once in front of it: the last turns may go outside, and all turns before them count
{
  const m = new Mod(), N = 3, S = 4;
  m.memory(1, 1, 'mem');
  // sum += f64[p] * f64[q]; p += 8; q += step; the sum so far is kept in memory at `out`
  for (const step of [8, 24, 800]) m.func([I32, I32, I32], [F64], [F64], [loop(undefined, [
    get(N), get(0), O.f64_load(0), get(1), O.f64_load(16), O.f64_mul, O.f64_add, set(N),
    get(0), i32(8), O.i32_add, set(0), get(1), i32(step), O.i32_add, set(1),
    get(2), i32(1), O.i32_sub, tee(2), brIf(0)]), get(N)], `dot${step}`);
  // a[p] = a[p] * 3 + n, 4 bytes each, which cannot be made with vectors as each turn needs the one before
  m.func([I32, I32], [I32], [I32], [loop(undefined, [
    get(0), get(0), O.i32_load(0), i32(3), O.i32_mul, get(2), O.i32_add, tee(2), O.i32_store(4),
    get(0), i32(4), O.i32_add, set(0), get(1), i32(1), O.i32_sub, tee(1), brIf(0)]), get(2)], 'chain');
  const e = m.make(), v = new DataView(e.mem.buffer), next = random(9);
  for (let i = 0; i < PAGE; i += 8) v.setFloat64(i, (next() >>> 0) / 7e8, true);
  for (const step of [8, 24, 800]) for (const n of [1, 2, 3, 4, 5, 17, 80]) for (const q of [0, 8, 1000, PAGE - 16 - step * n, PAGE - 16 - step * (n - 1), PAGE - 8]) {
    let sum = 0, out = false;
    for (let i = 0; i < n && !out; i++) {
      if (q + i * step + 24 > PAGE) out = true; else sum += v.getFloat64(64 + 8 * i, true) * v.getFloat64(q + 16 + i * step, true);
    }
    const what = `${n} turns of ${step} from ${q}`;
    if (q < 0) continue;
    if (out) traps(() => e[`dot${step}`](64, q, n), OUT, what); else eq(e[`dot${step}`](64, q, n), sum, what);
  }
  for (const [p, n] of [[0, 1], [0, 3], [0, 4], [4, 100], [PAGE - 40, 9], [PAGE - 40, 10], [PAGE - 40, 100], [PAGE - 41, 10], [PAGE - 8, 1], [PAGE - 4, 1], [PAGE - 400, 1 << 30]]) {
    const want = new Uint8Array(e.mem.buffer.slice(0)), w = new DataView(want.buffer);
    let last = 0, out = false;
    for (let i = 0; i < n && !out; i++) {
      if (p + 4 * i + 8 > PAGE) out = true;
      else w.setInt32(p + 4 * i + 4, last = (Math.imul(w.getInt32(p + 4 * i, true), 3) + last) | 0, true);
    }
    if (out) traps(() => e.chain(p, n), OUT, `chain ${p} ${n}`); else eq(e.chain(p, n), last, `chain ${p} ${n}`);
    const have = new Uint8Array(e.mem.buffer);
    eq(have.every((b, i) => b === want[i]), true, `memory after chain ${p} ${n}`);
  }
}

done('places');
