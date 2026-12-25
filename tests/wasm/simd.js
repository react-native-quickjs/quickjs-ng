// Vectors: every operation against the same thing done lane by lane here, and vectors wherever a value can be.
import { Mod, O, I32, I64, F32, F64, V128, i32, i64, f32, f64, get, set, tee, gget, gset, loop, brIf, call, callInd, V, v128, vload, vstore, selectT, FUNCREF } from './asm.js';
import { eq, throws, traps, invalid, random, done } from './lib.js';

const K = { b: [Uint8Array, 16], sb: [Int8Array, 16], h: [Uint16Array, 8], sh: [Int16Array, 8], w: [Uint32Array, 4], sw: [Int32Array, 4],
  q: [BigUint64Array, 2], sq: [BigInt64Array, 2], f: [Float32Array, 4], d: [Float64Array, 2] };
const as = (v, k) => new K[k][0](v.buffer, 0, K[k][1]);
// lanes of kind `k`, each from fn(lane number); the others are 0
const make = (k, fn, n = K[k][1]) => {
  const v = new Uint8Array(16), r = as(v, k);
  for (let i = 0; i < n; i++) r[i] = fn(i);
  return v;
};
const sat = (v, lo, hi) => (v < lo ? lo : v > hi ? hi : v);
const big = k => k === 'q' || k === 'sq';
const M = {};                           // the operations by number: [how, function of byte arrays and an int]
const un = (op, k, fn, n, from = k) => { M[op] = ['u', a => { const x = as(a, from); return make(k, i => fn(x[i], x, i), n); }]; };
const bin = (op, k, fn, from = k, n = undefined) => { M[op] = ['b', (a, b) => { const x = as(a, from), y = as(b, from); return make(k, i => fn(x[i], y[i], x, y, i), n); }]; };

[['b', 'sb', 35, 96, 118], ['h', 'sh', 45, 128, 150], ['w', 'sw', 55, 160, 182], ['q', 'sq', 0, 192, 0]].forEach(([u, s, cmp, base, mm]) => {
  const one = big(u) ? 1n : 1, zero = big(u) ? 0n : 0, bits = 128 / K[u][1], N = big(u) ? BigInt : x => x;
  const test = [(a, b) => a === b, (a, b) => a !== b, (a, b) => a < b, (a, b) => a > b, (a, b) => a <= b, (a, b) => a >= b];
  if (cmp) [[0, u], [1, u], [2, s], [2, u], [3, s], [3, u], [4, s], [4, u], [5, s], [5, u]].forEach(([t, k], i) => bin(cmp + i, s, (a, b) => (test[t](a, b) ? -1 : 0), k));
  else test.forEach((t, i) => bin(214 + i, s, (a, b) => (t(a, b) ? -one : zero)));
  un(base, u, a => (a < zero ? -a : a), undefined, s);
  un(base + 1, u, a => -a);
  M[base + 3] = ['i', a => +as(a, u).every(x => x !== zero)];
  M[base + 4] = ['i', a => as(a, s).reduce((r, x, i) => r | (x < zero ? 1 << i : 0), 0)];
  const shift = (op, k, fn) => { M[op] = ['s', (a, n) => { const x = as(a, k); return make(k, i => fn(x[i], N(n & (bits - 1)))); }]; };
  shift(base + 11, u, (a, n) => a << n);
  shift(base + 12, s, (a, n) => a >> n);
  shift(base + 13, u, (a, n) => (big(u) ? a >> n : a >>> n));
  bin(base + 14, u, (a, b) => a + b);
  bin(base + 17, u, (a, b) => a - b);
  if (mm) [[s, 0], [u, 0], [s, 1], [u, 1]].forEach(([k, max], i) => bin(mm + i, k, (a, b) => (max ? (a > b ? a : b) : a < b ? a : b)));
  if (bits < 32) {
    const lo = -(2 ** (bits - 1)), hi = -lo - 1, most = 2 ** bits - 1;
    bin(base + 15, s, (a, b) => sat(a + b, lo, hi));
    bin(base + 16, u, (a, b) => sat(a + b, 0, most));
    bin(base + 18, s, (a, b) => sat(a - b, lo, hi));
    bin(base + 19, u, (a, b) => sat(a - b, 0, most));
    bin(base + 27, u, (a, b) => (a + b + 1) >> 1);
    const wide = bits === 8 ? 'sh' : 'sw', H = K[wide][1];
    bin(base + 5, s, (a, b, x, y, i) => sat(i < H ? x[i] : y[i - H], lo, hi), wide);
    bin(base + 6, u, (a, b, x, y, i) => sat(i < H ? x[i] : y[i - H], 0, most), wide);
  }
  // to lanes twice as wide
  if (!big(u)) {
    const to = { b: 'h', h: 'w', w: 'q' }[u], H = K[to][1], W = big(to) ? BigInt : x => x, next = base + 32;
    [[s, 0], [s, H], [u, 0], [u, H]].forEach(([k, at], i) => {
      un(next + 7 + i, to, (a, x, j) => W(x[at + j]), undefined, k);
      bin(next + 28 + i, to, (a, b, x, y, j) => (big(to) ? W(x[at + j]) * W(y[at + j]) : Math.imul(x[at + j], y[at + j])), k);
    });
    if (to !== 'q') [s, u].forEach((k, i) => un((bits === 8 ? 124 : 126) + i, to, (a, x, j) => x[2 * j] + x[2 * j + 1], undefined, k));
  }
});
M[83] = ['i', a => +a.some(x => x !== 0)];
un(77, 'b', a => ~a);
bin(78, 'b', (a, b) => a & b);
bin(79, 'b', (a, b) => a & ~b);
bin(80, 'b', (a, b) => a | b);
bin(81, 'b', (a, b) => a ^ b);
const pick = (a, b, c) => make('b', i => (a[i] & c[i]) | (b[i] & ~c[i]));
M[82] = ['t', pick];
bin(14, 'b', (a, b, x) => (b < 16 ? x[b] : 0));
un(98, 'b', a => { let n = 0; for (; a; a &= a - 1) n++; return n; });
bin(130, 'sh', (a, b) => sat((a * b + 0x4000) >> 15, -32768, 32767));
bin(149, 'h', (a, b) => Math.imul(a, b));
bin(181, 'w', (a, b) => Math.imul(a, b));
bin(213, 'q', (a, b) => a * b);
bin(186, 'sw', (a, b, x, y, i) => x[2 * i] * y[2 * i] + x[2 * i + 1] * y[2 * i + 1], 'sh');
const nearest = x => { const r = Math.round(x); return Math.abs(x % 1) === 0.5 && r % 2 !== 0 ? r - 1 : r === 0 ? (Object.is(x, -0) || x < 0 ? -0 : 0) : r; };
[['f', 'w', 65, 224, [103, 104, 105, 106]], ['d', 'q', 71, 236, [116, 117, 122, 148]]].forEach(([k, bitsOf, cmp, base, round]) => {
  const all = k === 'f' ? -1 : -1n, none = k === 'f' ? 0 : 0n;
  [(a, b) => a === b, (a, b) => a !== b, (a, b) => a < b, (a, b) => a > b, (a, b) => a <= b, (a, b) => a >= b].forEach((t, i) => bin(cmp + i, bitsOf, (a, b) => (t(a, b) ? all : none), k));
  [Math.ceil, Math.floor, Math.trunc, nearest].forEach((fn, i) => un(round[i], k, fn));
  // these only change a bit, also of a NaN
  const sign = k === 'f' ? 0x80000000 : 1n << 63n;
  un(base, bitsOf, a => a & ~sign);
  un(base + 1, bitsOf, a => a ^ sign);
  un(base + 3, k, Math.sqrt);
  [(a, b) => a + b, (a, b) => a - b, (a, b) => a * b, (a, b) => a / b, (a, b) => Math.min(a, b), (a, b) => Math.max(a, b), (a, b) => (b < a ? b : a), (a, b) => (a < b ? b : a)]
    .forEach((fn, i) => bin(base + 4 + i, k, fn));
});
un(94, 'f', a => a, 2, 'd');
un(95, 'd', a => a, 2, 'f');
const toInt = (lo, hi) => a => (a !== a ? 0 : Math.trunc(sat(a, lo, hi))), S32 = toInt(-(2 ** 31), 2 ** 31 - 1), U32 = toInt(0, 2 ** 32 - 1);
un(248, 'sw', S32, 4, 'f');
un(249, 'w', U32, 4, 'f');
un(250, 'f', a => a, 4, 'sw');
un(251, 'f', a => a, 4, 'w');
un(252, 'sw', S32, 2, 'd');
un(253, 'w', U32, 2, 'd');
un(254, 'd', a => a, 2, 'sw');
un(255, 'd', a => a, 2, 'w');
// the relaxed ones, as this engine has decided them
[14, 248, 249, 252, 253, 0, 0, 0, 0, 82, 82, 82, 82, 232, 233, 244, 245, 130].forEach((op, i) => { if (op) M[0x100 + i] = M[op]; });
[[0x105, 'f', 1], [0x106, 'f', -1], [0x107, 'd', 1], [0x108, 'd', -1]].forEach(([op, k, sign]) => {
  const r = k === 'f' ? Math.fround : x => x;
  M[op] = ['t', (a, b, c) => { const x = as(a, k), y = as(b, k), z = as(c, k); return make(k, i => sign * r(x[i] * y[i]) + z[i]); }];
});
const dot = (a, b) => { const x = as(a, 'sb'), y = as(b, 'sb'); return make('sh', i => x[2 * i] * y[2 * i] + x[2 * i + 1] * y[2 * i + 1]); };
M[0x112] = ['b', dot];
M[0x113] = ['t', (a, b, c) => { const p = as(dot(a, b), 'sh'), z = as(c, 'sw'); return make('sw', i => p[2 * i] + p[2 * i + 1] + z[i]); }];

// another engine may decide otherwise
if (typeof process !== 'undefined') for (const op of Object.keys(M)) if (op >= 0x100) delete M[op];

const hex = v => [...v].map(b => b.toString(16).padStart(2, '0')).join('');
const FLOAT32 = new Set([94, 0x105, 0x106, 250, 251]), FLOAT64 = new Set([95, 0x107, 0x108, 254, 255]);
for (const [f, base, round] of [[FLOAT32, 224, [103, 104, 105, 106, 0x10d, 0x10e]], [FLOAT64, 236, [116, 117, 122, 148, 0x10f, 0x110]]]) {
  for (let i = 3; i < 12; i++) f.add(base + i);
  round.forEach(op => f.add(op));
}
// what a NaN looks like is left open where one is made
const plain = (op, v) => {
  const k = FLOAT32.has(op) ? 'f' : FLOAT64.has(op) ? 'd' : '', r = v.slice();
  if (k) as(v, k).forEach((x, i) => { if (x !== x) as(r, k)[i] = NaN; });
  return hex(r);
};

const rnd = random(7);
const special = [
  make('f', i => [0, -0, 1.5, -2.5][i]), make('f', i => [NaN, 1, Infinity, -Infinity][i]), make('f', i => [2 ** 31, 2 ** 32, -(2 ** 31), 4294967040][i]),
  make('f', i => [-0, 0, NaN, 0.5][i]), make('f', i => [3.5, 1e-40, -1, 16777217][i]), make('d', i => [0, -0][i]), make('d', i => [-0, 0][i]), make('d', i => [NaN, 2.5][i]), make('d', i => [2 ** 31, 2 ** 32 - 1][i]),
  make('d', i => [-(2 ** 31) - 0.5, 1e300][i]), make('d', i => [-Infinity, -0.5][i]), make('b', () => 0), make('b', () => 255), make('b', () => 128), make('b', i => i),
  make('h', () => 0x8000), make('w', () => 0x80000000), make('q', () => 1n << 63n), make('b', i => 255 - i * 7), make('q', i => BigInt(i)), make('sw', i => [1, -1, 0x7fffffff, 0][i]),
];
const some = () => (rnd() % 3 ? special[rnd() % special.length] : make('b', () => rnd()));

// one function for each operation: operands from memory, and the result back
{
  const m = new Mod(), ops = Object.keys(M).map(Number);
  m.memory(1, 1, 'mem');
  for (const op of ops) {
    const how = M[op][0], v = at => [i32(at), vload()];
    const code = [v(16), how === 'b' || how === 't' ? v(32) : how === 's' ? get(0) : [], how === 't' ? v(48) : [], V(op)];
    if (how === 'i') m.func([I32], [I32], [], code, `o${op}`);
    else m.func([I32], [], [V128], [code, set(1), i32(0), get(1), vstore()], `o${op}`);
    // the same with the second operand the first one as well, and the first one still needed
    if (how === 'b') m.func([], [], [V128], [i32(16), vload(), set(0), i32(0), get(0), get(0), V(op), get(0), V(81), vstore()], `t${op}`);
    if (how === 's') for (const n of [0, 1, 7, 8, 31, 63, 100]) m.func([], [], [], [i32(0), i32(16), vload(), i32(n), V(op), vstore()], `c${op}_${n}`);
  }
  const e = m.make(), mem = new Uint8Array(e.mem.buffer), out = () => mem.slice(0, 16);
  for (const op of ops) {
    const [how, fn] = M[op];
    for (let turn = 0; turn < 40; turn++) {
      const a = turn < special.length ? special[turn] : some(), b = some(), c = some(), n = rnd() % 130;
      mem.set(a, 16);
      mem.set(b, 32);
      mem.set(c, 48);
      const what = `operation ${op} of ${hex(a)} ${how === 's' ? n : hex(b)} ${hex(c)}`;
      if (how === 'i') {
        eq(e[`o${op}`](0), fn(a), what);
        continue;
      }
      e[`o${op}`](n);
      eq(plain(op, out()), plain(op, how === 's' ? fn(a, n) : fn(a, b, c)), what);
      if (how === 'b' && !FLOAT32.has(op) && !FLOAT64.has(op)) {
        const r = fn(a, a);
        e[`t${op}`]();
        eq(hex(out()), hex(make('b', i => r[i] ^ a[i])), `${what}, both the first`);
      }
      if (how === 's') for (const k of [0, 1, 7, 8, 31, 63, 100]) {
        e[`c${op}_${k}`]();
        eq(hex(out()), hex(fn(a, k)), `operation ${op} of ${hex(a)} by the constant ${k}`);
      }
    }
  }
}

// lanes, splats, shuffles, and the loads and stores of parts
{
  const m = new Mod(), L = [[21, 'sb', I32, 23], [22, 'b', I32, 23], [24, 'sh', I32, 26], [25, 'h', I32, 26], [27, 'sw', I32, 28], [29, 'sq', I64, 30], [31, 'f', F32, 32], [33, 'd', F64, 34]];
  m.memory(1, 1, 'mem');
  for (const [op, k, t, put] of L)
    for (let i = 0; i < K[k][1]; i++) {
      m.func([], [t], [], [i32(16), vload(), V(op, i)], `get${op}_${i}`);
      m.func([t], [], [], [i32(0), i32(16), vload(), get(0), V(put, i), vstore()], `set${op}_${i}`);
    }
  [['b', I32], ['h', I32], ['w', I32], ['q', I64], ['f', F32], ['d', F64]].forEach(([, t], i) => m.func([t], [], [], [i32(0), get(0), V(15 + i), vstore()], `splat${i}`));
  const masks = [Array.from({ length: 16 }, (_, i) => i), Array.from({ length: 16 }, (_, i) => 31 - i), Array.from({ length: 16 }, (_, i) => (i * 7) & 31), Array(16).fill(17), Array(16).fill(3)];
  masks.forEach((s, i) => {
    m.func([], [], [], [i32(0), i32(16), vload(), i32(32), vload(), V(13, s), vstore()], `shuffle${i}`);
    m.func([], [], [V128], [i32(0), i32(16), vload(), tee(0), get(0), V(13, s), vstore()], `same${i}`);
  });
  for (let op = 1; op <= 10; op++) m.func([I32], [], [], [i32(0), get(0), vload(op, 1), vstore()], `load${op}`);
  for (const op of [92, 93]) m.func([I32], [], [], [i32(0), get(0), vload(op, 1), vstore()], `load${op}`);
  for (let i = 0; i < 4; i++)
    for (let lane = 0; lane < 16 >> i; lane++) {
      m.func([I32], [], [], [i32(0), get(0), i32(16), vload(), vload(84 + i, 3, lane), vstore()], `loadlane${i}_${lane}`);
      m.func([I32], [], [], [get(0), i32(16), vload(), vload(88 + i, 3, lane)], `storelane${i}_${lane}`);
    }
  m.func([I32], [], [], [i32(0), get(0), vload(), vstore()], 'load');
  m.func([I32], [], [], [get(0), i32(16), vload(), vstore()], 'store');
  const e = m.make(), mem = new Uint8Array(e.mem.buffer), out = () => hex(mem.slice(0, 16));
  const a = make('b', () => rnd()), b = make('b', () => rnd());
  mem.set(a, 16);
  mem.set(b, 32);
  for (const [op, k, t] of L)
    for (let i = 0; i < K[k][1]; i++) {
      if (t !== F32 && t !== F64) eq(e[`get${op}_${i}`](), as(a, k)[i], `lane ${i}, ${op}`);
      const want = a.slice(), x = t === I64 ? -5n : t === I32 ? -5 : -5.5;
      as(want, k)[i] = x;
      e[`set${op}_${i}`](x);
      eq(out(), hex(want), `put into lane ${i}, ${op}`);
    }
  ['b', 'h', 'w', 'q', 'f', 'd'].forEach((k, i) => { const x = k === 'q' ? -123456789012n : -1234.5; e[`splat${i}`](x); eq(out(), hex(make(k, () => x)), `splat ${k}`); });
  masks.forEach((s, i) => {
    e[`shuffle${i}`]();
    eq(out(), hex(make('b', j => (s[j] < 16 ? a[s[j]] : b[s[j] - 16]))), `shuffle ${i}`);
    e[`same${i}`]();
    eq(out(), hex(make('b', j => a[s[j] & 15])), `shuffle ${i} of one vector`);
  });
  const part = (n, at) => { const v = new Uint8Array(16); v.set(mem.slice(at, at + n)); return v; };
  for (let at = 15; at < 40; at += 5) {
    ['sb', 'b', 'sh', 'h', 'sw', 'w'].forEach((k, i) => { e[`load${i + 1}`](at); const p = as(part(8, at + 1), k); eq(out(), hex(make(['h', 'w', 'q'][i >> 1], j => (i > 3 ? BigInt(p[j]) : p[j]))), `load${i + 1}`); });
    ['b', 'h', 'w', 'q'].forEach((k, i) => { e[`load${i + 7}`](at); const p = as(part(8, at + 1), k); eq(out(), hex(make(k, () => p[0])), `load${i + 7}`); });
    e.load92(at); eq(out(), hex(part(4, at + 1)), 'load32_zero');
    e.load93(at); eq(out(), hex(part(8, at + 1)), 'load64_zero');
    for (let i = 0; i < 4; i++)
      for (let lane = 0; lane < 16 >> i; lane++) {
        const want = a.slice(), n = 1 << i;
        want.set(mem.slice(at + 3, at + 3 + n), lane * n);
        e[`loadlane${i}_${lane}`](at);
        eq(out(), hex(want), 'load of a lane');
        mem.fill(9, 200, 240);
        e[`storelane${i}_${lane}`](200);
        eq(hex(mem.slice(200, 220)), `090909${hex(a.slice(lane * n, lane * n + n))}${'09'.repeat(17 - n)}`, 'store of a lane');
      }
  }
  for (const f of [e.load, e.store]) { f(65520); traps(() => f(65521), 'out of bounds'); traps(() => f(-1), 'out of bounds'); }
  e.load1(65527); traps(() => e.load1(65528), 'out of bounds');
  e.load93(65527); traps(() => e.load93(65528), 'out of bounds');
  e.storelane3_1(65525); traps(() => e.storelane3_1(65526), 'out of bounds');
}

// arguments in registers and on the stack, results, globals, tables, locals across calls, loops and choices
{
  const m = new Mod(), N = 11, vs = Array(N).fill(V128), mixed = vs.flatMap((v, i) => [v, [I32, F64, I64][i % 3]]);
  m.memory(1, 1, 'mem');
  const fill = n => V(17), bytes = make('w', i => i + 1);
  const sum = m.func(mixed, [V128, I32, V128], [], [mixed.map((t, i) => (t === V128 ? [get(i), i ? V(174) : []] : [])), get(1), get(0)], 'sum');
  const sig = m.type(mixed, [V128, I32, V128]);
  m.table(FUNCREF, 1);
  m.elem(i32(0), [sum]);
  const g = m.global(V128, true, v128(bytes), 'g'), c = m.global(V128, false, v128(bytes)), d = m.global(V128, true, gget(c));
  const args = mixed.map((t, i) => (t === V128 ? [get(0), i32(i), O.i32_add, fill()] : t === I32 ? i32(i) : t === F64 ? f64(i) : i64(i)));
  for (const [name, how] of [['direct', call(sum)], ['table', [i32(0), callInd(sig)]]])
    m.func([I32], [I32], [V128, V128, V128], [v128(bytes), set(1), args, how, set(2), O.drop, get(2), V(174), get(1), V(174), set(3), i32(0), get(3), vstore(), get(3), V(27, 3)], name);
  // many vectors alive in a loop with calls in it
  const M2 = 20;
  m.func([I32], [], Array(M2).fill(V128), [Array.from({ length: M2 }, (_, i) => [i32(i), fill(), set(i + 1)]),
    loop(undefined, Array.from({ length: M2 }, (_, i) => [get(i + 1), get(((i + 1) % M2) + 1), V(174), set(i + 1)]), get(0), call(m.n[0] - 1), O.drop,
      get(0), i32(1), O.i32_sub, tee(0), brIf(0)),
    i32(0), Array.from({ length: M2 }, (_, i) => [get(i + 1), i ? V(174) : []]), vstore()], 'many');
  m.func([I32], [], [V128], [i32(0), gget(g), gget(d), get(0), selectT(V128), gget(g), gget(d), get(0), O.select, V(174), vstore(), gget(g), i32(1), fill(), V(174), gset(g)], 'choose');
  // two that change places on every turn
  m.func([I32], [], [V128, V128, V128], [i32(1), fill(), set(1), i32(2), fill(), set(2), loop(undefined, get(1), set(3), get(2), set(1), get(3), set(2),
    get(0), i32(1), O.i32_sub, tee(0), brIf(0)), i32(0), get(1), vstore()], 'swap');
  const big = Array.from({ length: 9000 }, (_, i) => [get(1), i32(i), fill(), V(81), set(1)]);
  m.func([I32, V128, F64, V128], [V128], [V128, I32, F64], [big, get(1), get(3), V(174)]);
  m.func([], [], [], [i32(0), i32(5), i32(6), fill(), f64(1), i32(7), fill(), call(m.n[0] - 1), vstore()], 'large');
  const e = m.make(), out = () => as(new Uint8Array(e.mem.buffer).slice(0, 16), 'w');
  const total = N * 5 + mixed.reduce((r, t, i) => r + (t === V128 ? i : 0), 0) + 5;
  eq(e.direct(5), total + 4);
  eq(e.table(5), total + 4);
  const v = Array.from({ length: M2 }, (_, i) => i);
  for (let r = 0; r < 6; r++) for (let i = 0; i < M2; i++) v[i] += v[(i + 1) % M2];
  e.many(6);
  eq(out()[2], v.reduce((a, b) => a + b, 0) >>> 0);
  e.choose(0);
  eq(out()[1], 4);
  e.choose(1);
  eq(out()[1], 6);
  e.swap(3);
  eq(out()[0], 2);
  e.swap(4);
  eq(out()[0], 1);
  e.large();
  let x = 6;
  for (let i = 0; i < 9000; i++) x ^= i;
  eq(out()[3], x + 7);
  // JavaScript cannot have one
  throws(() => e.sum(), TypeError, 'v128');
  throws(() => e.g.value, TypeError, 'v128');
  throws(() => { e.g.value = 1; }, TypeError, 'v128');
  eq(new WebAssembly.Global({ value: 'v128' }) instanceof WebAssembly.Global, true);
  const h = new Mod(), f = h.importFunc('a', 'f', [V128], []), gi = h.importGlobal('a', 'g', V128, true);
  h.memory(1, 1, 'mem');
  h.func([], [], [], [i32(1), fill(), call(f)], 'call');
  h.func([], [I32], [], [gget(gi), V(27, 1)], 'read');
  const he = h.make({ a: { f() { throw new Error('called'); }, g: e.g } });
  throws(he.call, TypeError, 'v128');
  eq(he.read(), 4);
  throws(() => h.make({ a: { f() {}, g: 1 } }), WebAssembly.LinkError, 'v128');
}

// what is no valid module
const bad = (code, text, res = [V128]) => { const m = new Mod(); m.memory(1); m.func([], res, [], code); invalid(m, text); };
bad([v128(bytes16(0)), V(22, 16)], 'lane', [I32]);
bad([v128(bytes16(0)), i32(0), V(28, 4)], 'lane');
bad([v128(bytes16(0)), v128(bytes16(0)), V(13, bytes16(32))], 'lane');
bad([i32(0), v128(bytes16(0)), vload(87, 0, 2)], 'lane');
bad([i32(0), V(77)], 'mismatch');
bad([v128(bytes16(0)), i64(0), V(107)], 'mismatch');
bad([v128(bytes16(0)), V(154)], 'unknown opcode');
bad([V(0x114)], 'unknown opcode');
bad([i32(0), [0xfd, 0, 5, 0]], 'alignment');
function bytes16(v) { return Array(16).fill(v); }
done('simd');
