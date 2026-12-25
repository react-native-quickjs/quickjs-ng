// Every integer operation, with both operands in registers, with either one constant, and as the condition of a branch and of a select.
import { Mod, O, I32, I64, i32, i64, get, iff, set } from './asm.js';
import { eq, traps, random, done } from './lib.js';

const v32 = [0, 1, 2, 3, 5, 7, 8, 10, 16, 31, 32, 33, 63, 64, 100, 127, 128, 255, 256, 641, 1000, 32767, 32768, 65535, 65536, 0x7ffffffe, 0x7fffffff,
  -1, -2, -3, -5, -7, -8, -10, -100, -128, -129, -32768, -32769, -65536, -0x7fffffff, -0x80000000, 0x12345678, -0x12345678, 0x55555555, -0x55555556];
const v64 = [...v32.map(BigInt), 0xffffffffn, 0x100000000n, 0x100000001n, 0x7fffffffffffffffn, 0x7ffffffffffffffen, -0x8000000000000000n,
  -0x7fffffffffffffffn, 0x123456789abcdef0n, -0x123456789abcdef0n, 0x80000000n, -0x80000001n, 1n << 40n, -(1n << 40n)];
const rnd = random(12345);
for (let i = 0; i < 12; i++) {
  v32.push(rnd() | 0);
  v64.push(BigInt.asIntN(64, (BigInt(rnd()) << 32n) | BigInt(rnd())));
}

const DIV0 = 'divide by zero', REM0 = 'remainder by zero', OVER = 'divide result unrepresentable';
// The results over numbers of `n` bits, as BigInts; a string is a trap.
function model(n) {
  const S = x => BigInt.asIntN(n, x), U = x => BigInt.asUintN(n, x), N = BigInt(n), min = -(1n << (N - 1n));
  const rotl = (a, k) => { k = U(k) % N; return S((U(a) << k) | (U(a) >> (N - k))); };
  return {
    bin: {
      add: (a, b) => S(a + b), sub: (a, b) => S(a - b), mul: (a, b) => S(a * b),
      div_s: (a, b) => (b === 0n ? DIV0 : a === min && b === -1n ? OVER : S(a / b)),
      div_u: (a, b) => (b === 0n ? DIV0 : S(U(a) / U(b))),
      rem_s: (a, b) => (b === 0n ? REM0 : S(a % b)), rem_u: (a, b) => (b === 0n ? REM0 : S(U(a) % U(b))),
      and: (a, b) => a & b, or: (a, b) => a | b, xor: (a, b) => a ^ b,
      shl: (a, b) => S(a << (U(b) % N)), shr_s: (a, b) => a >> (U(b) % N), shr_u: (a, b) => S(U(a) >> (U(b) % N)),
      rotl, rotr: (a, b) => rotl(a, N - (U(b) % N)),
    },
    cmp: {
      eq: (a, b) => a === b, ne: (a, b) => a !== b, lt_s: (a, b) => a < b, lt_u: (a, b) => U(a) < U(b), gt_s: (a, b) => a > b,
      gt_u: (a, b) => U(a) > U(b), le_s: (a, b) => a <= b, le_u: (a, b) => U(a) <= U(b), ge_s: (a, b) => a >= b, ge_u: (a, b) => U(a) >= U(b),
    },
    un: {
      clz: a => N - BigInt(U(a) === 0n ? 0 : U(a).toString(2).length),
      ctz: a => { if (a === 0n) return N; let k = 0n; while (!((a >> k) & 1n)) k++; return k; },
      popcnt: a => BigInt([...U(a).toString(2)].filter(c => c === '1').length),
      extend8_s: a => BigInt.asIntN(8, a), extend16_s: a => BigInt.asIntN(16, a),
      ...(n === 64 ? { extend32_s: a => BigInt.asIntN(32, a) } : {}),
    },
  };
}

function check(n, p, T, C, vals) {
  const js = n === 32 ? Number : x => x, big = BigInt, m = model(n);

  for (const [name, f] of Object.entries(m.un)) {
    const mod = new Mod(), op = O[`${p}_${name}`];
    mod.func([T], [T], [], [get(0), op], 'reg');
    vals.forEach((a, i) => mod.func([], [T], [], [C(a), op], `c${i}`));
    const e = mod.make();
    vals.forEach((a, i) => {
      const want = js(f(big(a)));
      eq(e.reg(a), want, `${p}.${name} ${a}`);
      eq(e[`c${i}`](), want, `${p}.${name} constant ${a}`);
    });
  }
  {
    const mod = new Mod(), op = O[`${p}_eqz`];
    mod.func([T], [I32], [], [get(0), op], 'reg');
    mod.func([T], [I32], [], [get(0), op, iff(I32, i32(10), i32(20))], 'br');
    mod.func([T], [I32], [], [i32(10), i32(20), get(0), op, O.select], 'sel');
    mod.func([T], [I32], [], [get(0), op, O.i32_eqz], 'not');
    const e = mod.make();
    for (const a of vals) {
      const z = big(a) === 0n;
      eq(e.reg(a), +z, `${p}.eqz ${a}`);
      eq(e.br(a), z ? 10 : 20, `${p}.eqz branch ${a}`);
      eq(e.sel(a), z ? 10 : 20, `${p}.eqz select ${a}`);
      eq(e.not(a), +!z, `${p}.eqz twice ${a}`);
    }
  }
  const run = (g, want, what) => (typeof want === 'string' ? traps(g, want, what) : eq(g(), js(want), what));
  for (const [name, f] of Object.entries(m.bin)) {
    const mod = new Mod(), op = O[`${p}_${name}`];
    mod.func([T, T], [T], [], [get(0), get(1), op], 'reg');
    // the operands change places in their registers, and one of them is needed again
    mod.func([T, T], [T], [], [get(1), get(0), op], 'swap');
    mod.func([T, T], [T], [T], [get(0), get(1), op, set(2), get(2), get(0), O[`${p}_xor`], get(1), O[`${p}_xor`]], 'again');
    mod.func([T], [T], [], [get(0), get(0), op], 'self');
    vals.forEach((b, i) => {
      mod.func([T], [T], [], [get(0), C(b), op], `r${i}`);
      mod.func([T], [T], [], [C(b), get(0), op], `l${i}`);
    });
    const e = mod.make();
    for (const a of vals) {
      run(() => e.self(a), f(big(a), big(a)), `${p}.${name} ${a} ${a} same register`);
      vals.forEach((b, i) => {
        const want = f(big(a), big(b)), what = `${p}.${name} ${a} ${b}`;
        run(() => e.reg(a, b), want, what);
        run(() => e.swap(b, a), want, `${what} swapped`);
        run(() => e[`r${i}`](a), want, `${what} constant right`);
        run(() => e[`l${i}`](a), f(big(b), big(a)), `${p}.${name} ${b} ${a} constant left`);
        run(() => e.again(a, b), typeof want === 'string' ? want : want ^ big(a) ^ big(b), `${what} operands needed again`);
      });
    }
  }
  for (const [name, f] of Object.entries(m.cmp)) {
    const mod = new Mod(), op = O[`${p}_${name}`];
    mod.func([T, T], [I32], [], [get(0), get(1), op], 'reg');
    mod.func([T, T], [I32], [], [get(0), get(1), op, iff(I32, i32(1), i32(0))], 'br');
    mod.func([T, T], [I32], [], [get(0), get(1), op, O.i32_eqz, iff(I32, i32(0), i32(1))], 'nbr');
    mod.func([T, T], [T], [], [get(0), get(1), get(0), get(1), op, O.select], 'sel');
    vals.forEach((b, i) => {
      mod.func([T], [I32], [], [get(0), C(b), op], `r${i}`);
      mod.func([T], [I32], [], [C(b), get(0), op, iff(I32, i32(1), i32(0))], `l${i}`);
    });
    const e = mod.make();
    for (const a of vals)
      vals.forEach((b, i) => {
        const want = +f(big(a), big(b)), what = `${p}.${name} ${a} ${b}`;
        eq(e.reg(a, b), want, what);
        eq(e.br(a, b), want, `${what} branch`);
        eq(e.nbr(a, b), want, `${what} branch on the opposite`);
        eq(e.sel(a, b), want ? a : b, `${what} select`);
        eq(e[`r${i}`](a), want, `${what} constant right`);
        eq(e[`l${i}`](a), +f(big(b), big(a)), `${p}.${name} ${b} ${a} constant left, branch`);
      });
  }
}
check(32, 'i32', I32, i32, v32);
check(64, 'i64', I64, i64, v64);

// what one operation leaves is what the next one takes: upper halves have to be clean
{
  const mod = new Mod();
  mod.func([I32, I32], [I64], [], [get(0), get(1), O.i32_add, O.i64_extend_i32_u], 'addu');
  mod.func([I32, I32], [I64], [], [get(0), get(1), O.i32_mul, O.i64_extend_i32_s], 'muls');
  mod.func([I64], [I64], [], [get(0), O.i32_wrap_i64, O.i64_extend_i32_u], 'wrapu');
  mod.func([I64], [I64], [], [get(0), O.i32_wrap_i64, O.i64_extend_i32_s], 'wraps');
  mod.func([I64], [I64], [], [get(0), O.i32_wrap_i64, i32(1), O.i32_shr_u, O.i64_extend_i32_u], 'wrapshr');
  mod.func([I32], [I64], [], [get(0), O.i32_extend8_s, O.i64_extend_i32_u], 'ext8u');
  const e = mod.make();
  for (const a of v32)
    for (const b of v32) {
      eq(e.addu(a, b), BigInt((a + b) >>> 0), 'add, extend');
      eq(e.muls(a, b), BigInt(Math.imul(a, b)), 'mul, extend');
    }
  for (const a of v64) {
    eq(e.wrapu(a), BigInt.asUintN(32, a), 'wrap, extend_u');
    eq(e.wraps(a), BigInt.asIntN(32, a), 'wrap, extend_s');
    eq(e.wrapshr(a), BigInt.asUintN(32, a) >> 1n, 'wrap, shift');
  }
  for (const a of v32) eq(e.ext8u(a), BigInt(((a << 24) >> 24) >>> 0), 'extend8_s, extend_u');
}

// more values than there are registers, over a division, which needs fixed ones on x86-64
{
  const mod = new Mod(), n = 20, params = Array(4).fill(I32), locals = Array(n).fill(I32);
  const code = [];
  for (let i = 0; i < n; i++) code.push(get(i % 4), i32(i * 7 + 1), O.i32_mul, set(4 + i));
  code.push(get(0), get(1), O.i32_div_s);
  for (let i = 0; i < n; i++) code.push(get(4 + i), O.i32_add);
  code.push(get(2), get(3), O.i32_rem_u, O.i32_add);
  mod.func(params, [I32], locals, code, 'f');
  const e = mod.make();
  for (let k = 0; k < 200; k++) {
    const p = [rnd() | 0, (rnd() | 1) >> 3 || 1, rnd() | 0, rnd() | 1];
    let want = (p[0] / p[1]) | 0;
    for (let i = 0; i < n; i++) want = (want + Math.imul(p[i % 4], i * 7 + 1)) | 0;
    want = (want + ((p[2] >>> 0) % (p[3] >>> 0))) | 0;
    eq(e.f(...p), want, 'many values');
  }
}
done('int');
