// Conversions between the types, with the borders of every range.
import { Mod, O, I32, I64, F32, F64, get, f64, f32 } from './asm.js';
import { eq, traps, done } from './lib.js';

const UN = 'float unrepresentable in integer range';
const T = { i32: I32, i64: I64, f32: F32, f64: F64 }, R = Math.fround;
const near = [0, -0, 0.5, -0.5, 0.9999999999999999, -0.9999999999999999, 1, -1, 1.9, -1.9, 2147483646.5, 2147483647, 2147483647.5, 2147483647.9999998, 2147483648,
  -2147483647.5, -2147483648, -2147483648.5, -2147483648.9999995, -2147483649, 4294967294.5, 4294967295, 4294967295.5, 4294967295.9999995, 4294967296,
  9223372036854774784, 9223372036854775808, -9223372036854775808, -9223372036854777856, 18446744073709549568, 18446744073709551616, 1e20, -1e20, 1e300, -1e300,
  5e-324, -5e-324, Infinity, -Infinity, NaN, 123456789.75, -123456789.75, 4611686018427387904, 9007199254740993];
const trap = f => (typeof f === 'string' ? f : undefined);

for (const from of ['f32', 'f64'])
  for (const to of ['i32', 'i64'])
    for (const s of ['s', 'u']) {
      const m = new Mod(), op = O[`${to}_trunc_${from}_${s}`], sat = O[`${to}_trunc_sat_${from}_${s}`], n = to === 'i32' ? 32 : 64;
      const list = from === 'f32' ? [...new Set(near.map(R))] : near, C = from === 'f32' ? f32 : f64;
      const lo = s === 's' ? -(1n << BigInt(n - 1)) : 0n, hi = s === 's' ? (1n << BigInt(n - 1)) - 1n : (1n << BigInt(n)) - 1n;
      const out = x => (n === 32 ? Number(BigInt.asIntN(32, x)) : BigInt.asIntN(64, x));
      m.func([T[from]], [T[to]], [], [get(0), op], 'f');
      m.func([T[from]], [T[to]], [], [get(0), sat], 'sat');
      list.forEach((v, i) => {
        m.func([], [T[to]], [], [C(v), op], `f${i}`);
        m.func([], [T[to]], [], [C(v), sat], `sat${i}`);
      });
      const e = m.make();
      list.forEach((v, i) => {
        const what = `${to}.trunc_${from}_${s} ${v}`;
        let want, clip;
        if (v !== v) { want = UN; clip = 0n; }
        else if (!Number.isFinite(v)) { want = UN; clip = v < 0 ? lo : hi; }
        else {
          const x = BigInt(Math.trunc(v));
          want = x < lo || x > hi ? UN : x;
          clip = x < lo ? lo : x > hi ? hi : x;
        }
        for (const g of [() => e.f(v), () => e[`f${i}`]()])
          if (trap(want)) traps(g, want, what);
          else eq(g(), out(want), what);
        eq(e.sat(v), out(clip), `${what} saturating`);
        eq(e[`sat${i}`](), out(clip), `${what} saturating constant`);
      });
    }

// integers to floats; 64-bit ones to single precision are rounded once
{
  const m = new Mod();
  for (const to of ['f32', 'f64'])
    for (const from of ['i32', 'i64'])
      for (const s of ['s', 'u']) m.func([T[from]], [T[to]], [], [get(0), O[`${to}_convert_${from}_${s}`]], `${to}${from}${s}`);
  m.func([F32], [F64], [], [get(0), O.f64_promote_f32], 'promote');
  m.func([F64], [F32], [], [get(0), O.f32_demote_f64], 'demote');
  const e = m.make();
  const i32s = [0, 1, -1, 2, 100, 0x7fffffff, -0x80000000, -0x7fffffff, 16777217, -16777217, 0x7fffff80, 0x7fffffbf, 0x7fffffc0, -2, 33554435];
  const i64s = [...i32s.map(BigInt), 0x7fffffffffffffffn, -0x8000000000000000n, 0x20000000000001n, 0x20000000000003n, 0xffffffffn, 0x100000000n, -0x100000001n,
    0x7ffffffffffffc00n, 0x7ffffffffffffbffn, 0x7ffffffffffffe00n, 0x8000004000000001n - (1n << 64n), 0x8000004000000000n - (1n << 64n), 0x4000004000000001n,
    0x4000004000000000n, 0x7fffffbfffffffffn, 0x7fffffc000000000n, 0xfffffffffffffbffn - (1n << 64n), 0xfffffffffffffc00n - (1n << 64n), 0x8000000000000401n - (1n << 64n)];
  // A whole number to a float of `bits` bits, to the nearest, a tie to the even one.
  const round = (x, bits) => {
    const neg = x < 0n;
    let a = neg ? -x : x, k = 0n;
    const over = a.toString(2).length - bits;
    if (over > 0) {
      k = BigInt(over);
      const rest = a & ((1n << k) - 1n), half = 1n << (k - 1n);
      a >>= k;
      if (rest > half || (rest === half && a & 1n)) a++;
    }
    const v = Number(a) * 2 ** Number(k);
    return neg ? -v : v;
  };
  for (const [list, from, n] of [[i32s, 'i32', 32], [i64s, 'i64', 64]])
    for (const v of list) {
      const s = BigInt(v), u = BigInt.asUintN(n, s);
      eq(e[`f64${from}s`](v), round(s, 53), `f64.convert_${from}_s ${v}`);
      eq(e[`f64${from}u`](v), round(u, 53), `f64.convert_${from}_u ${v}`);
      eq(e[`f32${from}s`](v), round(s, 24), `f32.convert_${from}_s ${v}`);
      eq(e[`f32${from}u`](v), round(u, 24), `f32.convert_${from}_u ${v}`);
    }
  for (const v of near) {
    eq(e.demote(v), R(v), `demote ${v}`);
    eq(e.promote(R(v)), R(v), `promote ${v}`);
  }
}

// a value that is not used still traps
{
  const m = new Mod();
  m.func([F64], [], [], [get(0), O.i32_trunc_f64_s, O.drop], 'f');
  const e = m.make();
  eq(e.f(1), undefined, 'fits');
  traps(() => e.f(1e10), UN, 'dropped');
}
done('convert');
