// Calls that return for their function: they go on without end, whatever the arguments are and wherever they lie.
import { Mod, O, I32, I64, F32, F64, V128, FUNCREF, i32, i64, f64, get, iff, call, rcall, rcallInd, V } from './asm.js';
import { eq, same, throws, done } from './lib.js';

const MANY = 300000;                    // more frames than any stack has room for

// a function that calls itself, and two that call each other, straight and through a table
{
  const m = new Mod();
  m.func([I32, I64], [I64], [], [get(0), O.i32_eqz, iff(I64, get(1), [get(0), i32(1), O.i32_sub, get(1), get(0), O.i64_extend_i32_u, O.i64_add, rcall(0)])], 'sum');
  m.func([I32], [I32], [], [get(0), O.i32_eqz, iff(I32, i32(1), [get(0), i32(1), O.i32_sub, rcall(2)])], 'even');
  m.func([I32], [I32], [], [get(0), O.i32_eqz, iff(I32, i32(0), [get(0), i32(1), O.i32_sub, rcall(1)])], 'odd');
  const t = m.type([I32, I32], [I32]);
  m.func([I32, I32], [I32], [], [get(0), O.i32_eqz, iff(I32, get(1), [get(0), i32(1), O.i32_sub, get(1), i32(3), O.i32_add, get(0), i32(1), O.i32_and, rcallInd(t)])], 'table');
  m.func([I32, I32], [I32], [], [get(0), get(1), rcall(3)]);
  m.table(FUNCREF, 4);
  m.elem(i32(0), [3, 4, 0]);
  m.func([I32], [I32], [], [i32(5), i32(6), get(0), rcallInd(t)], 'any');
  const e = m.make();
  eq(e.sum(MANY, 0n), BigInt(MANY) * BigInt(MANY + 1) / 2n);
  eq(e.even(MANY), 1);
  eq(e.odd(MANY), 0);
  eq(e.table(MANY, 1), 3 * MANY + 1);
  eq(e.any(0), 21);
  throws(() => e.any(2), WebAssembly.RuntimeError, 'signature mismatch');
  throws(() => e.any(3), WebAssembly.RuntimeError, 'signature mismatch');
  throws(() => e.any(4), WebAssembly.RuntimeError, 'out of bounds');
}

// from each number of arguments to each other one, so that the area on the stack grows and shrinks; all arguments arrive, and the caller of the
// first function has its own values still
{
  const probe = new Mod();
  probe.func([V128], [], [], []);
  const kinds = [I32, F64, I64, F32, V128].slice(0, WebAssembly.validate(probe.bytes()) ? 5 : 4), counts = [0, 1, 7, 9, 10, 15, 24, 31], m = new Mod();
  // the first parameter says how many calls are still to come; argument i is i
  const params = counts.map(n => [I32, ...Array.from({ length: n }, (_, i) => kinds[(i * 3 + n) % kinds.length])]);
  const value = (t, i) => (t === I32 ? i32(i) : t === I64 ? i64(i) : t === F64 ? f64(i) : t === F32 ? [f64(i), O.f32_demote_f64] : [i32(i), V(17)]);
  const toF64 = t => (t === I32 ? O.f64_convert_i32_s : t === I64 ? O.f64_convert_i64_s : t === F32 ? O.f64_promote_f32 : t === V128 ? [V(27, 3), O.f64_convert_i32_s] : []);
  const args = k => params[k].slice(1).map((t, i) => value(t, i + 1));
  const next = (k, left) => (left * 5 + k * 3 + (left >> 3)) & 7;
  params.forEach((p, k) => m.func(p, [F64], [], [
    get(0), O.i32_eqz, iff(undefined, [f64(k), p.slice(1).map((t, i) => [get(i + 1), toF64(t), O.f64_add]), 0x0f]),
    params.map((_, j) => [get(0), i32(5), O.i32_mul, i32(k * 3), O.i32_add, get(0), i32(3), O.i32_shr_u, O.i32_add, i32(7), O.i32_and, i32(j), O.i32_eq,
      iff(undefined, [get(0), i32(1), O.i32_sub, args(j), rcall(j)])]),
    O.unreachable], `f${k}`));
  params.forEach((_, k) => m.func([I32, I32, F64, I64], [F64, I32, F64, I64], [], [get(0), args(k), call(k), get(1), get(2), get(3)], `around${k}`));
  const e = m.make();
  const want = (k, left) => { while (left > 0) k = next(k, left--); return k + (counts[k] * (counts[k] + 1)) / 2; };
  for (let k = 0; k < 8; k++) {
    for (let n = 0; n < 40; n++) same(e[`around${k}`](n, 7, 0.5, 9n), [want(k, n), 7, 0.5, 9n], `${n} calls from function ${k}`);
    eq(e[`around${k}`](MANY, 7, 0.5, 9n)[0], want(k, MANY));
  }
}

// several results; functions of JavaScript and of other instances, which are called and then returned from
{
  const other = new Mod();
  const big = Array.from({ length: 12 }, () => I32);
  other.func(big, [I32, I64], [], [big.map((_, i) => [get(i), i ? O.i32_add : []]), i64(8)], 'far');
  const m = new Mod(), js = m.importFunc('e', 'js', [I32], [I32]), far = m.importFunc('e', 'far', big, [I32, I64]);
  m.func([I32], [I32], [], [get(0), i32(1), O.i32_add, rcall(js)], 'js');
  m.func([I32], [I32, I64], [], [big.map(() => get(0)), rcall(far)], 'far');
  const two = m.func([I32], [I32, I64], [], [get(0), get(0), O.i64_extend_i32_s]);
  m.func([I32], [I32, I64], [], [get(0), rcall(two)], 'two');
  m.table(FUNCREF, 2);
  m.elem(i32(0), [js, far]);
  m.func([I32], [I32], [], [get(0), i32(0), rcallInd(m.type([I32], [I32]))], 'jsTable');
  m.func([I32], [I32, I64], [], [big.map(() => get(0)), i32(1), rcallInd(m.type(big, [I32, I64]))], 'farTable');
  m.func([I32], [I32, I64, I32], [], [get(0), call(two), get(0)], 'after');
  // a call that is built into the function around it
  const small = m.func([I32], [I32], [], [get(0), rcall(js)]);
  m.func([I32], [I32], [], [get(0), call(small), get(0), O.i32_add], 'inside');
  const e = m.make({ e: { js: x => { if (x === 13) throw new RangeError('no'); return x * 2; }, far: other.make().far } });
  eq(e.js(4), 10);
  eq(e.jsTable(4), 8);
  same(e.far(2), [24, 8n]);
  same(e.farTable(3), [36, 8n]);
  same(e.two(-1), [-1, -1n]);
  same(e.after(5), [5, 5n, 5]);
  eq(e.inside(3), 9);
  throws(() => e.js(12), RangeError, 'no');
  throws(() => e.jsTable(13), RangeError, 'no');
}
done('tail');
