// What the interpreter does with its frame and register: values that stay where they are until needed, instructions that do the work of several,
// frames with many slots, and calls between instances.
import { Mod, O, I32, I64, F32, F64, V128, FUNCREF, EXTERNREF, i32, i64, f64, get, set, tee, block, loop, iff, br, brIf, brTable, call, callInd, rcall,
  rcallInd, vload, vstore, V, memGrow } from './asm.js';
import { eq, same, traps, throws, random, done } from './lib.js';

const OUT = 'memory access out of bounds', PAGE = 65536;

// a local that changes while its old value is still to be used, and results that go to locals
{
  const m = new Mod();
  m.func([I32, I32], [I32], [], [get(0), get(0), i32(1), O.i32_add, set(0), get(0), i32(10), O.i32_mul, O.i32_add], 'old');
  m.func([I32, I32], [I32, I32], [], [get(0), get(1), set(0), set(1), get(0), get(1)], 'swap');
  m.func([I32, I32], [I32, I32], [], [get(1), get(0)], 'swapResults');
  m.func([I32, I64, F64], [F64, I64, I32, I32], [], [get(2), get(1), get(0), get(0)], 'turn');
  m.func([I32], [I32], [I32], [get(0), i32(3), O.i32_mul, tee(1), get(1), O.i32_add, get(1), O.i32_sub, get(0), tee(0), O.i32_add], 'tee');
  m.func([I32], [I32], [I32], [get(0), i32(5), O.i32_add, tee(0), get(0), i32(1), O.i32_shl, set(0), get(0), O.i32_xor], 'teeSelf');
  m.func([I32], [I32], [I32], [get(1), get(0), iff(undefined, [i32(7), set(1)], [i32(8), set(1)]), get(1), O.i32_add], 'overIf');
  m.func([I32], [I32], [I32], [get(0), block(undefined, get(0), O.i32_eqz, brIf(0), i32(40), set(0)), get(0), O.i32_add], 'overBlock');
  m.func([I32], [I32], [I32], [get(0), loop(undefined, get(0), i32(1), O.i32_sub, tee(0), brIf(0)), get(0), O.i32_sub], 'overLoop');
  const e = m.make();
  eq(e.old(5, 0), 65);
  same(e.swap(1, 2), [2, 1]);
  same(e.swapResults(1, 2), [2, 1]);
  same(e.turn(1, 2n, 3.5), [3.5, 2n, 1, 1]);
  eq(e.tee(7), 28);
  eq(e.teeSelf(4), 9 ^ 18);
  same([e.overIf(1), e.overIf(0)], [7, 8]);
  same([e.overBlock(0), e.overBlock(2)], [0, 42]);
  eq(e.overLoop(9), 9);
}

// expressions of the kinds that are done together, against JavaScript; all locals are looked at in the end
{
  const rnd = random(20251225), pick = l => l[rnd() % l.length], OPS = {
    i32_add: (a, b) => a + b, i32_sub: (a, b) => a - b, i32_mul: Math.imul, i32_and: (a, b) => a & b, i32_or: (a, b) => a | b, i32_xor: (a, b) => a ^ b,
    i32_shl: (a, b) => a << b, i32_shr_u: (a, b) => a >>> b, i32_shr_s: (a, b) => a >> b, i32_rotl: (a, b) => (a << b) | (a >>> (-b & 31)), i32_eq: (a, b) => a === b, i32_ne: (a, b) => a !== b,
    i32_lt_s: (a, b) => a < b, i32_lt_u: (a, b) => a >>> 0 < b >>> 0, i32_gt_s: (a, b) => a > b, i32_gt_u: (a, b) => a >>> 0 > b >>> 0,
    i32_le_s: (a, b) => a <= b, i32_le_u: (a, b) => a >>> 0 <= b >>> 0, i32_ge_s: (a, b) => a >= b, i32_ge_u: (a, b) => a >>> 0 >= b >>> 0 };
  const names = Object.keys(OPS), numbers = [0, 1, 2, 3, 4, 7, 8, 16, 31, 32, 33, 255, -1, -2, 32767, 32768, -32768, -32769, 65535, 65536, 0x7fffffff, -0x80000000], N = 4;
  // each gives code, and a function on the state: locals `l` and memory `d`
  const tree = depth => {
    const k = depth === 0 ? rnd() % 2 : 2 + rnd() % 9;
    if (k === 0) { const v = pick(numbers); return [i32(v), () => v]; }
    if (k === 1) { const n = rnd() % N; return [get(n), s => s.l[n]]; }
    if (k < 8) {
      const n = k < 5 ? pick(['i32_add', 'i32_shl', 'i32_and', 'i32_xor', 'i32_rotl', 'i32_shr_u', 'i32_or']) : pick(names), f = OPS[n], [ac, a] = tree(depth - 1), [bc, b] = tree(rnd() % 2 ? 0 : depth - 1);
      return [[ac, bc, O[n]], s => { const x = a(s); return f(x, b(s)) | 0; }];
    }
    if (k === 8) {
      const [ac, a] = tree(depth - 1), [bc, b] = tree(depth - 1), [cc, c] = tree(depth - 1);
      return [[ac, bc, cc, O.select], s => { const x = a(s), y = b(s); return c(s) ? x : y; }];
    }
    if (k === 9) { const [ac, a] = tree(depth - 1), n = rnd() % N; return [[ac, tee(n)], s => (s.l[n] = a(s))]; }
    // an address in range: base + index * 4 + offset, with what the sum loses on the way
    const [ac, a] = tree(depth - 1), off = pick([0, 4, 100]), at = pick([0, 8, 1000]), sh = rnd() % 4;
    return [[ac, i32(255), O.i32_and, i32(sh), O.i32_shl, i32(at), O.i32_add, O.i32_load(off)], s => s.d.getInt32(((a(s) & 255) << sh) + at + off, true)];
  };
  const state = () => ({ l: Array.from({ length: N }, () => pick(numbers)), d: new DataView(new ArrayBuffer(4096)) });
  for (let round = 0; round < 150; round++) {
    const m = new Mod(), parts = [], code = [];
    m.memory(1, 1, 'mem');
    for (let i = 0; i < 6; i++) {
      const [vc, v] = tree(3), n = rnd() % N, kind = rnd() % 4;
      if (kind === 0) { code.push(vc, set(n)); parts.push(s => { s.l[n] = v(s); }); }
      else if (kind === 1) {
        const o = pick([0, 12, 2000]);
        code.push(get(n), i32(1020), O.i32_and, i32(o), O.i32_add, vc, O.i32_store(4));
        parts.push(s => { const at = (s.l[n] & 1020) + o + 4; s.d.setInt32(at, v(s), true); });
      } else if (kind === 2) {
        const [wc, w] = tree(1);
        code.push(vc, iff(undefined, [wc, set(n)], [get(n), i32(1), O.i32_add, set(n)]));
        parts.push(s => { s.l[n] = v(s) ? w(s) : (s.l[n] + 1) | 0; });
      } else {
        // a loop that counts in a local of its own
        const step = pick([1, 3, -1]), times = 1 + rnd() % 5, unsigned = step > 0 && rnd() % 2;
        code.push(i32(0), set(N), loop(undefined, get(n), vc, O.i32_xor, set(n), get(N), i32(step), O.i32_add, tee(N), i32(step * times),
          step < 0 ? O.i32_gt_s : unsigned ? O.i32_lt_u : pick([O.i32_ne, O.i32_lt_s]), brIf(0)));
        parts.push(s => { for (let j = 0; j < times; j++) { const x = s.l[n]; s.l[n] = x ^ v(s); } });
      }
    }
    m.func(Array(N).fill(I32), Array(N).fill(I32), [I32], [code, Array.from({ length: N }, (_, i) => get(i))], 'f');
    const e = m.make(), s = state(), mem = new DataView(e.mem.buffer);
    for (let i = 0; i < 4096; i += 4) { const x = rnd() | 0; s.d.setInt32(i, x, true); mem.setInt32(i, x, true); }
    for (let i = 0; i < 4; i++) {
      s.l = state().l;
      const args = [...s.l], got = e.f(...args);
      parts.forEach(p => p(s));
      same(got, s.l, `round ${round} (${args})`);
    }
    let sum = 0, want = 0;
    for (let i = 0; i < 4096; i += 4) { sum = Math.imul(sum, 31) + mem.getInt32(i, true) | 0; want = Math.imul(want, 31) + s.d.getInt32(i, true) | 0; }
    eq(sum, want, `round ${round}: memory`);
  }
}

// comparisons that choose, with the numbers at the ends of the ranges, of both sizes
{
  const list = [0n, 1n, -1n, 32767n, 32768n, -32768n, -32769n, 0x7fffffffn, 0x80000000n, -0x80000000n, 0xffffffffn, 0x7fffffffffffffffn, -0x8000000000000000n];
  const test = { eq: (a, b) => a === b, ne: (a, b) => a !== b, lt: (a, b) => a < b, gt: (a, b) => a > b, le: (a, b) => a <= b, ge: (a, b) => a >= b };
  for (const [T, t, C, bits] of [[I32, 'i32', i32, 32], [I64, 'i64', i64, 64]])
    for (const n of ['eq', 'ne', 'lt_s', 'lt_u', 'gt_s', 'gt_u', 'le_s', 'le_u', 'ge_s', 'ge_u']) {
      const op = O[`${t}_${n}`], m = new Mod(), values = bits === 32 ? list.slice(0, 11) : list, to = v => (bits === 32 ? Number(BigInt.asIntN(32, v)) : v);
      const f = test[n.slice(0, 2)], cut = v => (n.endsWith('_u') ? BigInt.asUintN(bits, v) : BigInt.asIntN(bits, v));
      m.func([T, T, F64, F64], [F64], [], [get(2), get(3), get(0), get(1), op, O.select], 'sel');
      m.func([T, T], [I32], [], [i32(1), get(0), get(1), op, brIf(0), O.drop, i32(0)], 'br');
      values.forEach((v, i) => {
        m.func([T], [I64], [], [i64(5), i64(6), get(0), C(to(v)), op, O.select], `sel${i}`);
        m.func([T], [I32], [], [get(0), C(to(v)), op, iff(I32, i32(1), i32(0))], `if${i}`);
        m.func([T], [I32], [], [get(0), C(0), O[`${t}_add`], C(to(v)), op, O.i32_eqz, iff(I32, i32(1), i32(0))], `not${i}`);
      });
      const e = m.make();
      for (const a of values)
        values.forEach((b, i) => {
          const want = f(cut(a), cut(b)), what = `${t}.${n} ${a} ${b}`;
          eq(e.sel(to(a), to(b), 1.5, 2.5), want ? 1.5 : 2.5, what);
          eq(e.br(to(a), to(b)), +want, what);
          eq(e[`sel${i}`](to(a)), want ? 5n : 6n, what);
          eq(e[`if${i}`](to(a)), +want, what);
          eq(e[`not${i}`](to(a)), +!want, what);
        });
    }
}

// addresses that are sums: the sum has 32 bits, the offset is added without loss, and a trap comes before anything is written
{
  const m = new Mod();
  m.memory(1, 1, 'mem');
  const sum = c => [get(0), i32(c), O.i32_add], index = [get(0), get(1), i32(3), O.i32_shl, O.i32_add], two = [get(0), get(1), O.i32_add];
  m.func([I32], [I32], [], [sum(-8), O.i32_load(4)], 'back');
  m.func([I32, I32], [I64], [], [index, O.i64_load(8)], 'index');
  m.func([I32, I32], [I32], [], [two, O.i32_load8_u(1)], 'two');
  m.func([I32, F64], [F64], [], [get(1), sum(16), O.f64_load(), O.f64_sub], 'less');
  m.func([I32, F64], [F64], [], [get(1), get(0), O.f64_load(16), O.f64_mul], 'times');
  m.func([I32, F64], [], [], [sum(16), get(1), f64(1), O.f64_add, O.f64_store()], 'put');
  m.func([I32, I32], [], [], [sum(65530), get(1), O.i32_store(0)], 'edge');
  m.func([I32], [], [], [sum(4), i32(77), O.i32_store(PAGE - 8)], 'number');
  const e = m.make(), d = new DataView(e.mem.buffer);
  d.setInt32(4, 1234, true);
  d.setBigInt64(8 + 40, 99n, true);
  d.setFloat64(24, 2.5, true);
  d.setUint8(PAGE - 1, 200);
  eq(e.back(8), 1234);
  traps(() => e.back(0), OUT);
  traps(() => e.back(7), OUT);
  eq(e.index(0, 5), 99n);
  eq(e.index(48, -1), 99n);
  eq(e.index(-8, 6), 99n);
  traps(() => e.index(0, -1), OUT);
  eq(e.two(-2, PAGE), 200);
  traps(() => e.two(-1, PAGE), OUT);
  traps(() => e.two(-1, 0), OUT);
  same([e.less(8, 10), e.times(8, 10)], [7.5, 25]);
  traps(() => e.less(PAGE - 23, 0), OUT);
  traps(() => e.times(-16, 1), OUT);
  e.put(-8, 4);
  eq(d.getFloat64(8, true), 5);
  e.edge(2, 7);
  eq(d.getInt32(PAGE - 4, true), 7);
  traps(() => e.edge(3, -1), OUT);
  eq(d.getInt32(PAGE - 4, true), 7, 'nothing was written');
  e.number(0);
  eq(d.getInt32(PAGE - 4, true), 77);
  traps(() => e.number(1), OUT);
}

// more slots than an operand can name; vectors take two
{
  const probe = new Mod();
  probe.func([V128], [], [], []);
  const wide = WebAssembly.validate(probe.bytes()) ? V128 : I32;
  const m = new Mod(), FAR = 40050, many = [...Array(40000).fill(wide), ...Array(100).fill(I32)];
  m.memory(1);
  m.func([I32, I32], [I32], many, [get(0), set(FAR), get(1), set(FAR + 1), get(FAR), get(FAR + 1), O.i32_sub, tee(FAR - 1), get(FAR - 1), O.i32_mul, get(FAR + 40), O.i32_add,
    get(FAR), get(FAR + 1), O.i32_lt_s, iff(I32, [get(FAR), i32(100), O.i32_add], [get(FAR + 1)]), O.i32_add], 'wide');
  m.func([I32], [I32], many, [i32(0), set(FAR), loop(undefined, get(FAR), get(0), O.i32_add, set(FAR), get(0), i32(-1), O.i32_add, tee(0), brIf(0)), get(FAR), get(0), get(FAR), call(2), O.i32_add], 'loop');
  m.func([I32, I32], [I32], [], [get(0), get(1), i32(2), O.i32_mul, O.i32_add]);
  m.func([I32], [I32, F64, I32], many, [get(0), set(FAR), get(FAR), f64(2.5), get(FAR), i32(1), O.i32_add], 'many');
  const e = m.make();
  eq(e.wide(3, 5), 4 + 103);
  eq(e.wide(9, 2), 49 + 2);
  eq(e.loop(1000), 500500 * 3);
  same(e.many(6), [6, 2.5, 7]);
}

// frames of many sizes on top of each other, until there is no more room; and all is well afterwards
{
  const m = new Mod();
  m.func([I32, I64], [I64], Array(20).fill(I64), [get(0), O.i32_eqz, iff(I64, get(1), [get(1), set(12), get(0), i32(1), O.i32_sub, get(1), i64(1), O.i64_add, call(1), get(12), O.i64_add])], 'deep');
  m.func([I32, I64], [I64], [I32], [get(0), O.i32_eqz, iff(I64, get(1), [i64(3), get(0), i32(1), O.i32_sub, get(1), call(0), O.i64_add])]);
  m.func([], [], [], [call(2)], 'endless');
  m.func([], [I32], Array(500).fill(F64), [call(3)], 'large');
  const e = m.make();
  eq(e.deep(3, 1n), 9n);
  for (let i = 0; i < 3; i++) {
    throws(() => e.endless(), Error, '', 'recursion without end');
    throws(() => e.large(), Error, '', 'the same with large frames');
    eq(e.deep(3, 1n), 9n);
  }
}

// calls between instances, each with its memory: straight, through a table, and for ever
{
  const tab = new WebAssembly.Table({ element: 'anyfunc', initial: 4 });
  const make = (at, imports) => {
    const m = new Mod(), t = m.type([I32, I32], [I32]);
    m.importTable('e', 'tab', FUNCREF, 4);
    const other = imports ? m.importFunc('e', 'far', [I32, I32], [I32, F64]) : undefined;
    m.memory(1, 3);
    m.data(i32(0), [at + 1]);
    const base = m.n[0];
    // adds what its own memory has, here before and after the call
    m.func([I32, I32], [I32], [], [get(0), O.i32_eqz, iff(I32, get(1), [get(1), i32(0), O.i32_load8_u(), O.i32_add, set(1),
      get(0), i32(1), O.i32_sub, get(1), i32(1 - at), callInd(t), i32(0), O.i32_load8_u(), O.i32_add])], 'turns');
    m.func([I32, I32], [I32], [], [get(0), O.i32_eqz, iff(I32, get(1), [get(0), i32(1), O.i32_sub, get(1), i32(0), O.i32_load8_u(), O.i32_add, i32(3 - at), rcallInd(t)])], 'tail');
    m.func([I32, I32], [I32, F64], [], [memGrowBy(1), O.drop, get(0), get(1), O.i32_add, i32(PAGE), O.i32_load(), O.i32_add, f64(at + 0.5)], 'far');
    if (imports) {
      m.func([I32], [I32, F64, I32], [], [get(0), i32(4), call(other), i32(0), O.i32_load8_u()], 'near');
      m.func([I32], [I32, F64], [], [get(0), i32(5), rcall(other)], 'nearTail');
    }
    m.elem(i32(at), [base]);
    m.elem(i32(2 + at), [base + 1]);
    return m.make({ e: { tab, far: imports } });
  }, memGrowBy = n => [i32(n), memGrow];
  const a = make(0), b = make(1, a.far);
  eq(a.turns(10, 0), 5 * 1 + 5 * 2 + 15);
  eq(b.turns(9, 100), 100 + 2 * (5 * 2 + 4 * 1));
  // compiled ones take stack for this
  eq(a.tail(300, 0), 150 * 3);
  eq(b.tail(301, 0), 150 * 3 + 2);
  same(b.near(3), [7, 0.5, 2]);
  same(b.nearTail(3), [8, 0.5]);
  throws(() => a.turns(100000000, 0), Error, '', 'recursion between instances');
  eq(a.turns(2, 0), 6);
}

// references that only the frame has, while the program asks for new objects in between and loops
{
  const m = new Mod(), fresh = m.importFunc('e', 'fresh', [I32], [EXTERNREF]), look = m.importFunc('e', 'look', [EXTERNREF], [I32]);
  m.func([I32], [I32], [EXTERNREF, I32, I32], [get(0), call(fresh), get(0), i32(1), O.i32_add, call(fresh), set(1),
    loop(undefined, i32(1), call(fresh), O.drop, get(2), i32(1), O.i32_add, tee(2), i32(3000), O.i32_lt_u, brIf(0)),
    call(look), get(1), call(look), O.i32_add], 'hold');
  m.func([I32, EXTERNREF], [I32], [EXTERNREF], [get(0), O.i32_eqz, iff(I32, [get(1), call(look)], [i32(5), call(fresh), set(2), get(0), i32(1), O.i32_sub, get(0), call(fresh), call(3), get(2), call(look), O.i32_add])], 'nest');
  const e = m.make({ e: { fresh: n => ({ n, more: [n, String(n)] }), look: o => o.n + o.more[0] - Number(o.more[1]) } });
  eq(e.hold(20), 41);
  eq(e.nest(100, { n: 0, more: [0, '0'] }), 501);
}

// an error of JavaScript goes through interpreted frames, and they can be entered again from inside
{
  const m = new Mod(), js = m.importFunc('e', 'js', [I32], [I32]);
  m.func([I32], [I32], [I32], [get(0), i32(2), O.i32_mul, set(1), get(0), call(js), get(1), O.i32_add], 'f');
  let e;
  const boom = new Error('boom');
  e = m.make({ e: { js: n => { if (n > 50) throw boom; if (n === 0) return 0; if (n === 7) { try { e.f(99); } catch (x) { eq(x, boom); } } return e.f(n - 1); } } });
  eq(e.f(10), 110);
  try { e.f(60); eq(1, 0); } catch (x) { eq(x, boom); }
  eq(e.f(7), 56);
}

// a jump table that takes a value along, to places with different numbers of values below it
{
  const m = new Mod();
  m.func([I32], [I32], [I32], [i32(1000), block(I32, i32(1), i32(2), block(I32, i32(3), i32(4), get(0), i32(10), O.i32_mul, get(0), brTable([0, 1, 0], 1)), i32(5), O.i32_add, O.i32_add, O.i32_add), O.i32_add], 'f');
  const e = m.make();
  same([0, 1, 2, 3, -1].map(n => e.f(n)), [1008, 1010, 1028, 1030, 990]);
}

// vectors: loads and stores at sums, a value that is kept over one that takes the register, and bytes next to each other
{
  const probe = new Mod();
  probe.func([V128], [], [], []);
  if (WebAssembly.validate(probe.bytes())) {
    const m = new Mod();
    m.memory(1, 1, 'mem');
    m.func([I32, I32], [], [V128, V128], [get(0), i32(16), O.i32_add, vload(), tee(2), get(0), get(1), i32(4), O.i32_shl, O.i32_add, vload(0, 16), tee(3), V(110),
      get(2), get(3), V(113), V(81), set(2), get(0), get(2), get(3), V(81), get(2), V(110), vstore(64)], 'f');
    m.func([I32], [I32], [], [get(0), i32(PAGE - 16), O.i32_add, vload(), V(83)], 'edge');
    m.func([I32], [I32], [], [get(0), i32(8), O.i32_add, vload(1), V(27, 1)], 'half');
    const e = m.make(), b = new Uint8Array(e.mem.buffer), rnd = random(5);
    for (let i = 0; i < 64; i++) b[i] = rnd();
    e.f(0, 1);
    for (let i = 0; i < 16; i++) {
      const x = b[16 + i], y = b[32 + i], z = ((x + y) ^ (x - y)) & 255;
      eq(b[64 + i], ((z ^ y) + z) & 255, `byte ${i}`);
    }
    eq(e.edge(0), 0);
    traps(() => e.edge(1), OUT);
    eq(e.half(0), (b[10] << 24 >> 24) << 16 >> 16 & 0xffff | b[11] << 24 >> 8 & 0xffff0000);
  }
}
done('frame');
