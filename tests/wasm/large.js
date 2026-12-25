// Functions of all sizes: ones that are built into their callers, ones too large for the full optimizer, many of them, many blocks and loops.
import { Mod, O, I32, I64, F64, FUNCREF, i32, i64, f64, get, set, tee, call, callInd, block, loop, iff, brIf, brTable, gget, gset } from './asm.js';
import { eq, traps, random, done } from './lib.js';

const rnd = random(4711);

// A random program of locals and arithmetic, and the same in JavaScript. `n` statements over `k` locals.
function program(n, k) {
  const code = [], js = [];
  const ops = [['i32_add', (a, b) => `(${a}+${b})|0`], ['i32_sub', (a, b) => `(${a}-${b})|0`], ['i32_mul', (a, b) => `Math.imul(${a},${b})`],
    ['i32_xor', (a, b) => `${a}^${b}`], ['i32_and', (a, b) => `${a}&${b}`], ['i32_or', (a, b) => `${a}|${b}`], ['i32_shl', (a, b) => `${a}<<${b}`],
    ['i32_shr_s', (a, b) => `${a}>>${b}`], ['i32_shr_u', (a, b) => `(${a}>>>${b})|0`], ['i32_lt_s', (a, b) => `+(${a}<${b})`], ['i32_ge_u', (a, b) => `+((${a}>>>0)>=(${b}>>>0))`]];
  const val = () => {
    if (rnd() % 4 === 0) { const c = rnd() % 3 ? (rnd() % 200) - 100 : rnd() | 0; return [i32(c), `(${c})`]; }
    const i = rnd() % k;
    return [get(i), `v${i}`];
  };
  const some = (n, depth) => {
    for (let i = 0; i < n; i++) {
      const d = rnd() % k, [a, ja] = val(), [b, jb] = val(), [name, f] = ops[rnd() % ops.length];
      if (depth < 3 && rnd() % 12 === 0) {
        code.push(a, 0x04, 0x40);
        js.push(`if(${ja}){`);
        some(rnd() % 6, depth + 1);
        code.push(O.else);
        js.push('}else{');
        some(rnd() % 6, depth + 1);
        code.push(O.end);
        js.push('}');
      } else {
        code.push(a, b, O[name], set(d));
        js.push(`v${d}=${f(ja, jb)};`);
      }
    }
  };
  some(n, 0);
  const names = Array.from({ length: k }, (_, i) => `v${i}`);
  code.push(names.map((_, i) => get(i)), Array(k - 1).fill(O.i32_xor));
  return { code, f: new Function(...names, `${js.join('')}return ${names.join('^')};`) };
}
for (const [n, k] of [[5, 2], [40, 3], [40, 30], [400, 12], [3000, 20], [9000, 60], [30000, 200]]) {
  const p = program(n, k), m = new Mod();
  m.func(Array(k).fill(I32), [I32], [], p.code, 'f');
  const e = m.make();
  for (let t = 0; t < 5; t++) {
    const a = Array.from({ length: k }, () => rnd() | 0);
    eq(e.f(...a), p.f(...a), `${n} statements, ${k} locals`);
  }
}

// small functions are built into their callers: values, traps, returns out of the middle, their own locals starting at 0
{
  const m = new Mod();
  m.memory(1);
  const g = m.global(I32, true, i32(0));
  const max = m.func([I32, I32], [I32], [], [get(0), get(1), get(0), get(1), O.i32_gt_s, O.select]);
  const early = m.func([I32], [I32], [], [get(0), i32(10), O.i32_gt_s, iff(undefined, [i32(100), O.return]), get(0)]);
  const zero = m.func([I32], [I32], [I32], [get(1), get(0), O.i32_add, tee(1)]);
  const count = m.func([], [], [], [gget(g), i32(1), O.i32_add, gset(g)]);
  const load = m.func([I32], [I32], [], [get(0), O.i32_load()]);
  const two = m.func([I32], [I32, I32], [], [get(0), i32(1), O.i32_add, get(0), i32(2), O.i32_mul]);
  const sum = m.func([I32], [I32], [I32], [loop(undefined, get(1), get(0), O.i32_add, set(1), get(0), i32(1), O.i32_sub, tee(0), brIf(0)), get(1)]);
  const nest = m.func([I32], [I32], [], [get(0), call(early), call(zero), get(0), call(max)]);
  m.func([I32, I32], [I32], [], [get(0), get(1), call(max), get(1), get(0), call(max), O.i32_add], 'max');
  m.func([I32], [I32], [], [get(0), call(early), i32(1), O.i32_add], 'early');
  m.func([I32], [I32], [I32], [loop(undefined, get(1), get(0), call(zero), O.i32_add, set(1), get(0), i32(1), O.i32_sub, tee(0), brIf(0)), get(1)], 'zero');
  m.func([], [I32], [], [call(count), call(count), call(count), gget(g)], 'count');
  m.func([I32], [I32], [], [call(count), get(0), call(load), call(count)], 'load');
  m.func([I32], [I32], [], [get(0), call(two), O.i32_mul], 'two');
  m.func([I32], [I32], [], [get(0), call(sum), get(0), call(sum), O.i32_add], 'sum');
  m.func([I32], [I32], [], [get(0), call(nest)], 'nest');
  m.func([], [I32], [], [i32(3), i32(9), call(max), call(early), i32(40), call(early), O.i32_add], 'known');
  const e = m.make();
  eq(e.max(3, -5), 6);
  eq(e.early(5), 6);
  eq(e.early(11), 101);
  eq(e.zero(10), 55);
  eq(e.count(), 3);
  traps(() => e.load(65535), 'memory access');
  eq(e.count(), 7, 'what came before the trap');
  eq(e.two(5), 60);
  eq(e.sum(10), 110);
  eq(e.nest(5), 5);
  eq(e.nest(50), 100);
  eq(e.known(), 109);
}

// many functions, called directly and through a table; more code than is compiled at once
{
  const m = new Mod(), v = m.type([I32], [I32]), N = 3000;
  const first = m.n[0], fs = [];
  for (let i = 0; i < N; i++)
    fs.push(m.func([I32], [I32], [], [get(0), i32(i), O.i32_xor, i32(i * 77 + 3), O.i32_mul, i32(5), O.i32_rotl, i === 0 ? [] : i % 50 === 0 ? call(first + i - 50) : [],
      get(0), i32(i & 31), O.i32_shr_u, O.i32_add]));
  m.table(FUNCREF, N);
  m.elem(i32(0), fs);
  m.func([I32, I32], [I32], [], [get(1), get(0), callInd(v)], 'f');
  const e = m.make();
  const f = (i, x) => {
    let r = Math.imul(x ^ i, i * 77 + 3);
    r = (r << 5) | (r >>> 27);
    if (i !== 0 && i % 50 === 0) r = f(i - 50, r);
    return (r + (x >>> (i & 31))) | 0;
  };
  for (let k = 0; k < 2; k++) for (let i = N - 1; i >= 0; i -= 7) eq(e.f(i, i * 12345), f(i, i * 12345), `function ${i}`);
}

// many loops in a row and in each other, a long br_table, deep blocks
{
  const m = new Mod();
  m.func([I32], [I32], [I32, I32], [Array.from({ length: 700 }, (_, i) => [get(0), set(1), loop(undefined, get(2), get(1), i32(i), O.i32_xor, O.i32_add, set(2),
    get(1), i32(1), O.i32_sub, tee(1), brIf(0))]), get(2)], 'row');
  let c = [get(1), i32(1), O.i32_add, set(1)];
  const D = 12;
  for (let i = 0; i < D; i++) c = [i32(0), set(2 + i), loop(undefined, c, get(2 + i), i32(1), O.i32_add, tee(2 + i), get(0), O.i32_lt_s, brIf(0))];
  m.func([I32], [I32], Array(D + 1).fill(I32), [c, get(1)], 'nest');
  let b = [get(0), brTable(Array.from({ length: 1000 }, (_, i) => i), 1000)];
  for (let i = 0; i < 1000; i++) b = [block(undefined, b), i32(i * 3), O.return];
  m.func([I32], [I32], [], [block(undefined, b), i32(-1)], 'table');
  let d = [get(0), brIf(499), i32(5), set(1)];
  for (let i = 0; i < 500; i++) d = block(undefined, d);
  m.func([I32], [I32], [I32], [d, get(1)], 'deep');
  const e = m.make();
  let want = 0;
  for (let i = 0; i < 700; i++) for (let k = 4; k > 0; k--) want = (want + (k ^ i)) | 0;
  eq(e.row(4), want);
  eq(e.nest(2), 1 << D);
  for (const i of [0, 1, 500, 999]) eq(e.table(i), i * 3);
  eq(e.table(1000), -1);
  eq(e.table(-1), -1);
  eq(e.deep(0), 5);
  eq(e.deep(1), 0);
}

// integers and floats of all sizes under pressure in one function
{
  const m = new Mod(), N = 40, T = [I32, I64, F64], C = [i32, i64, f64], A = [O.i32_add, O.i64_add, O.f64_add];
  const locals = Array.from({ length: N }, (_, i) => T[i % 3]);
  m.func([I32], [F64], locals, [locals.map((_, i) => [C[i % 3](i), set(i + 1)]),
    loop(undefined, locals.map((_, i) => [get(i + 1), get(((i + 3) % N) % 3 === i % 3 ? ((i + 3) % N) + 1 : i + 1), A[i % 3], set(i + 1)]),
      get(0), i32(1), O.i32_sub, tee(0), brIf(0)),
    f64(0), locals.map((_, i) => [get(i + 1), i % 3 === 0 ? O.f64_convert_i32_s : i % 3 === 1 ? O.f64_convert_i64_s : [], O.f64_add])], 'f');
  const v = Array.from({ length: N }, (_, i) => i);
  for (let r = 0; r < 10; r++) for (let i = 0; i < N; i++) v[i] += v[((i + 3) % N) % 3 === i % 3 ? (i + 3) % N : i];
  eq(m.make().f(10), v.reduce((a, b) => a + b, 0));
}
done('large');
