// Every floating-point operation. The expected results come from the engine's own arithmetic; bits are looked at where they are defined.
import { Mod, O, I32, I64, F32, F64, i32, f32, f64, f32bits, f64bits, get, iff } from './asm.js';
import { eq, random, done } from './lib.js';

const vals = [0, -0, 1, -1, 0.5, -0.5, 1.5, -1.5, 2.5, -2.5, 3.5, 0.49999999999999994, -0.49999999999999994, 0.1, -0.1, 4, 9, 2, 100.25, -100.75,
  8388607.5, 8388608, 8388609, 16777216, 16777217, 4503599627370495.5, 4503599627370496, 4503599627370497, 9007199254740991, -9007199254740992, 1e10, -1e10,
  2147483647, 2147483648, -2147483648, -2147483649, 4294967295, 4294967296, 1e300, -1e300, 1e-300, 5e-324, -5e-324, 1.401298464324817e-45,
  1.1754943508222875e-38, 3.4028234663852886e38, 1.7976931348623157e308, Infinity, -Infinity, NaN];
const rnd = random(777);
for (let i = 0; i < 12; i++) vals.push((rnd() - 2 ** 31) * 2 ** ((rnd() % 80) - 40));

const nearest = x => {
  if (!Number.isFinite(x) || Math.abs(x) >= 2 ** 52 || x === 0) return x;
  const f = Math.floor(x), d = x - f, r = d < 0.5 ? f : d > 0.5 ? f + 1 : f % 2 === 0 ? f : f + 1;
  return r === 0 && (x < 0 || Object.is(x, -0)) ? -0 : r;
};
const neg = x => Object.is(x, -0) || x < 0;
const un = { abs: Math.abs, neg: x => -x, ceil: Math.ceil, floor: Math.floor, trunc: Math.trunc, nearest, sqrt: Math.sqrt };
const bin = {
  add: (a, b) => a + b, sub: (a, b) => a - b, mul: (a, b) => a * b, div: (a, b) => a / b, min: Math.min, max: Math.max,
  copysign: (a, b) => (neg(a) === neg(b) ? a : -a),
};
const cmp = { eq: (a, b) => a === b, ne: (a, b) => a !== b, lt: (a, b) => a < b, gt: (a, b) => a > b, le: (a, b) => a <= b, ge: (a, b) => a >= b };

function check(p, T, C, round, list) {
  const e1 = new Mod();
  for (const n of Object.keys(un)) e1.func([T], [T], [], [get(0), O[`${p}_${n}`]], n);
  const u = e1.make();
  for (const [n, f] of Object.entries(un)) for (const a of list) eq(u[n](a), round(f(a)), `${p}.${n} ${a}`);

  for (const [n, f] of Object.entries(bin)) {
    const m = new Mod(), op = O[`${p}_${n}`];
    m.func([T, T], [T], [], [get(0), get(1), op], 'reg');
    m.func([T, T], [T], [], [get(1), get(0), op], 'swap');
    m.func([T], [T], [], [get(0), get(0), op], 'self');
    list.forEach((b, i) => {
      m.func([T], [T], [], [get(0), C(b), op], `r${i}`);
      m.func([T], [T], [], [C(b), get(0), op], `l${i}`);
    });
    const e = m.make();
    for (const a of list) {
      // the sign of a NaN is not visible from here
      if (a === a) eq(e.self(a), round(f(a, a)), `${p}.${n} ${a} with itself`);
      list.forEach((b, i) => {
        if (n === 'copysign' && b !== b) return;
        const want = round(f(a, b));
        eq(e.reg(a, b), want, `${p}.${n} ${a} ${b}`);
        eq(e.swap(b, a), want, `${p}.${n} ${a} ${b} swapped`);
        eq(e[`r${i}`](a), want, `${p}.${n} ${a} ${b} constant right`);
        if (n !== 'copysign' || a === a) eq(e[`l${i}`](a), round(f(b, a)), `${p}.${n} ${b} ${a} constant left`);
      });
    }
  }
  for (const [n, f] of Object.entries(cmp)) {
    const m = new Mod(), op = O[`${p}_${n}`];
    m.func([T, T], [I32], [], [get(0), get(1), op], 'reg');
    m.func([T, T], [I32], [], [get(0), get(1), op, iff(I32, i32(1), i32(0))], 'br');
    m.func([T, T], [I32], [], [get(0), get(1), op, O.i32_eqz, iff(I32, i32(1), i32(0))], 'nbr');
    m.func([T, T], [I32], [], [i32(1), i32(0), get(0), get(1), op, O.select], 'sel');
    m.func([T, T], [T], [], [get(0), get(1), get(0), get(1), op, O.select], 'fsel');
    m.func([T, T], [T], [], [get(0), get(1), get(0), get(1), op, O.i32_eqz, O.select], 'nfsel');
    const e = m.make();
    for (const a of list)
      for (const b of list) {
        const want = +f(a, b), what = `${p}.${n} ${a} ${b}`;
        eq(e.reg(a, b), want, what);
        eq(e.br(a, b), want, `${what} branch`);
        eq(e.nbr(a, b), 1 - want, `${what} branch on the opposite`);
        eq(e.sel(a, b), want, `${what} select`);
        eq(e.fsel(a, b), want ? a : b, `${what} select of floats`);
        eq(e.nfsel(a, b), want ? b : a, `${what} select on the opposite`);
      }
  }
}
check('f64', F64, f64, x => x, vals);
check('f32', F32, f32, Math.fround, [...new Set(vals.map(Math.fround))]);

// bits that have to stay as they are
{
  const m = new Mod();
  const nans64 = [0x7ff8000000000000n, 0xfff8000000000001n, 0x7ff0000000000001n, 0xfff4000000000123n, 0x7fffffffffffffffn];
  const nans32 = [0x7fc00000, 0xffc00001, 0x7f800001, 0xffa00123, 0x7fffffff];
  m.memory(1);
  nans64.forEach((b, i) => {
    m.func([], [I64], [], [f64bits(b), O.i64_reinterpret_f64], `d${i}`);
    m.func([], [I64], [], [f64bits(b), O.f64_neg, O.i64_reinterpret_f64], `dn${i}`);
    m.func([], [I64], [], [f64bits(b), O.f64_abs, O.i64_reinterpret_f64], `da${i}`);
    m.func([], [I64], [], [f64bits(b), f64(-1), O.f64_copysign, O.i64_reinterpret_f64], `dc${i}`);
  });
  nans32.forEach((b, i) => {
    m.func([], [I32], [], [f32bits(b), O.i32_reinterpret_f32], `s${i}`);
    m.func([], [I32], [], [f32bits(b), O.f32_neg, O.i32_reinterpret_f32], `sn${i}`);
    m.func([], [I32], [], [f32bits(b), O.f32_abs, O.i32_reinterpret_f32], `sa${i}`);
    m.func([], [I32], [], [f32bits(b), f32(-1), O.f32_copysign, O.i32_reinterpret_f32], `sc${i}`);
  });
  m.func([I64], [I64], [], [get(0), O.f64_reinterpret_i64, O.i64_reinterpret_f64], 'id64');
  m.func([I32], [I32], [], [get(0), O.f32_reinterpret_i32, O.i32_reinterpret_f32], 'id32');
  m.func([I64], [I64], [], [i32(8), get(0), O.f64_reinterpret_i64, O.f64_store(), i32(8), O.f64_load(), O.i64_reinterpret_f64], 'mem64');
  m.func([I32], [I32], [], [i32(8), get(0), O.f32_reinterpret_i32, O.f32_store(), i32(8), O.f32_load(), O.i32_reinterpret_f32], 'mem32');
  // a NaN that an operation makes is a quiet one
  m.func([F64, F64], [I32], [], [get(0), get(1), O.f64_div, O.i64_reinterpret_f64, 0x42, 51, O.i64_shr_u, O.i32_wrap_i64, i32(0xfff), O.i32_and], 'quiet');
  const e = m.make(), S = x => BigInt.asIntN(64, x), sign = 1n << 63n;
  nans64.forEach((b, i) => {
    eq(e[`d${i}`](), S(b), 'constant bits');
    eq(e[`dn${i}`](), S(b ^ sign), 'neg of a NaN');
    eq(e[`da${i}`](), S(b & ~sign), 'abs of a NaN');
    eq(e[`dc${i}`](), S(b | sign), 'copysign of a NaN');
    eq(e.id64(S(b)), S(b), 'reinterpret 64');
    eq(e.mem64(S(b)), S(b), 'load and store 64');
  });
  nans32.forEach((b, i) => {
    eq(e[`s${i}`](), b | 0, 'constant bits 32');
    eq(e[`sn${i}`](), b ^ -0x80000000, 'neg of a NaN 32');
    eq(e[`sa${i}`](), b & 0x7fffffff, 'abs of a NaN 32');
    eq(e[`sc${i}`](), b | -0x80000000, 'copysign of a NaN 32');
    eq(e.id32(b | 0), b | 0, 'reinterpret 32');
    eq(e.mem32(b | 0), b | 0, 'load and store 32');
  });
  eq(e.quiet(0, 0), 0xfff, 'a NaN from a division is quiet');
}

// single precision is rounded after every operation
{
  const m = new Mod();
  m.func([F32, F32, F32], [F32], [], [get(0), get(1), O.f32_mul, get(2), O.f32_add], 'mad');
  m.func([F32, F32], [F32], [], [get(0), O.f64_promote_f32, get(1), O.f64_promote_f32, O.f64_mul, O.f32_demote_f64], 'wide');
  const e = m.make(), R = Math.fround;
  for (let i = 0; i < 300; i++) {
    const [a, b, c] = [rnd() / 3, rnd() / 7, rnd()].map(R);
    eq(e.mad(a, b, c), R(R(a * b) + c), 'mul, add');
    eq(e.wide(a, b), R(a * b), 'promote, mul, demote');
  }
}
done('float');
