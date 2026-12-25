// Blocks, loops, branches with values, several results, br_table, unreachable code.
import { Mod, O, I32, I64, F64, i32, i64, f64, get, set, tee, block, loop, iff, br, brIf, brTable, call, selectT } from './asm.js';
import { eq, same, traps, done } from './lib.js';

{
  const m = new Mod();
  // the sum of 1..n
  m.func([I32], [I32], [I32], [
    block(undefined, loop(undefined, get(0), O.i32_eqz, brIf(1), get(1), get(0), O.i32_add, set(1), get(0), i32(1), O.i32_sub, set(0), br(0))), get(1)], 'sum');
  const fac = m.n[0];
  m.func([I64], [I64], [], [get(0), O.i64_eqz, iff(I64, i64(1), [get(0), get(0), i64(1), O.i64_sub, call(fac), O.i64_mul])], 'fac');
  const fib = m.n[0];
  m.func([I32], [I32], [], [get(0), i32(2), O.i32_lt_s, iff(I32, get(0), [get(0), i32(1), O.i32_sub, call(fib), get(0), i32(2), O.i32_sub, call(fib), O.i32_add])], 'fib');
  // two loops, one in the other, with values that go around both
  m.func([I32, I32], [I32], [I32, I32, I32], [
    loop(undefined, i32(0), set(3), loop(undefined, get(4), get(2), get(3), O.i32_mul, O.i32_add, get(4), i32(3), O.i32_shl, O.i32_xor, set(4),
      get(3), i32(1), O.i32_add, tee(3), get(1), O.i32_lt_s, brIf(0)), get(2), i32(1), O.i32_add, tee(2), get(0), O.i32_lt_s, brIf(0)), get(4)], 'nest');
  // two variables that change places on every turn
  m.func([I32, I32, I32], [I32], [I32], [
    loop(undefined, get(0), set(3), get(1), set(0), get(3), set(1), get(2), i32(1), O.i32_sub, tee(2), brIf(0)), get(0), i32(1000), O.i32_mul, get(1), O.i32_add], 'swap');
  const e = m.make();
  eq(e.sum(0), 0, 'sum');
  eq(e.sum(100000), 705082704, 'sum');
  eq(e.fac(20n), 2432902008176640000n, 'fac');
  eq(e.fib(20), 6765, 'fib');
  const nest = (n, k) => { let v = 0, i = 0, j; do { j = 0; do { v = ((v + Math.imul(i, j)) | 0) ^ (v << 3); } while (++j < k); } while (++i < n); return v; };
  for (const [n, k] of [[1, 1], [3, 5], [40, 17]]) eq(e.nest(n, k), nest(n, k), 'nest');
  eq(e.swap(1, 2, 1), 2001, 'swap once');
  eq(e.swap(1, 2, 2), 1002, 'swap twice');
  eq(e.swap(1, 2, 7), 2001, 'swap seven times');
}

// br_table: every index, the ones behind the last, a value that goes with the branch, one target for many
{
  const m = new Mod();
  m.func([I32], [I32], [], [
    block(undefined, block(undefined, block(undefined, block(undefined, get(0), brTable([0, 1, 2, 1], 3)), i32(10), O.return), i32(20), O.return), i32(30), O.return), i32(40)], 'f');
  m.func([I32], [I32], [], [block(I32, block(I32, i32(7), get(0), brTable([0, 1, 0], 1)), i32(100), O.i32_add)], 'value');
  m.func([I32], [I32], [], [block(undefined, get(0), brTable([], 0)), i32(5)], 'none');
  const many = Array.from({ length: 300 }, (_, i) => i % 3);
  m.func([I32], [I32], [], [block(undefined, block(undefined, block(undefined, get(0), brTable(many, 2)), i32(0), O.return), i32(1), O.return), i32(2)], 'many');
  // a loop is a target, and the state of a small machine goes around it
  m.func([I32], [I32], [I32, I32], [
    loop(undefined, get(2), i32(1), O.i32_add, set(2), block(undefined, block(undefined, block(undefined, get(1), brTable([0, 1], 2)),
      i32(1), set(1), br(2)), get(0), i32(1), O.i32_sub, tee(0), O.i32_eqz, O.i32_eqz, set(1), get(0), brIf(1), i32(2), set(1), br(1))), get(2)], 'machine');
  m.func([], [I32], [], [block(undefined, block(undefined, i32(1), brTable([0, 1], 0)), i32(3), O.return), i32(4)], 'known');
  const e = m.make();
  same([0, 1, 2, 3, 4, 100, -1, -0x80000000].map(e.f), [10, 20, 30, 20, 40, 40, 40, 40], 'br_table');
  same([0, 1, 2, 3, -1].map(e.value), [107, 7, 107, 7, 7], 'br_table with a value');
  eq(e.none(3), 5, 'br_table with only a default');
  for (let i = 0; i < 310; i++) eq(e.many(i), i < 300 ? i % 3 : 2, 'a long br_table');
  const machine = n => { let s = 0, k = 0; for (;;) { k++; if (s === 0) { s = 1; continue; } if (s === 1) { n--; s = +(n !== 0); if (n) continue; s = 2; continue; } return k; } };
  for (const n of [1, 2, 5]) eq(e.machine(n), machine(n), 'machine');
  eq(e.known(), 4, 'br_table with a known index');
}

// several values in and out of blocks, loops, ifs, functions
{
  const m = new Mod(), two = m.type([I32, I32], [I32, I32]), out2 = m.type([], [I32, I64]);
  const swap = m.func([I32, I32], [I32, I32], [], [get(1), get(0)], 'swap');
  m.func([I32, I32], [I32], [], [get(0), get(1), call(swap), O.i32_sub], 'use');
  m.func([I32, I32], [I32, I32], [], [get(0), get(1), block({ type: two }, i32(1), O.i32_add)], 'block');
  m.func([I32], [I32], [], [i32(0), get(0), loop({ type: two }, tee(0), O.i32_add, get(0), i32(1), O.i32_sub, get(0), i32(1), O.i32_gt_s, brIf(0)), O.drop], 'loop');
  m.func([I32], [I32, I64], [], [get(0), iff({ type: out2 }, [i32(1), i64(2)], [i32(3), i64(4)])], 'if');
  m.func([], [I32, F64, I64, I32, F64], [], [i32(1), f64(2.5), i64(-3), i32(4), f64(-0)], 'five');
  const five = m.n[0] - 1;
  m.func([], [F64], [F64, I32, I64, F64, I32], [call(five), set(0), set(1), set(2), set(3), set(4), get(4), O.f64_convert_i32_s, get(3), O.f64_add,
    get(2), O.f64_convert_i64_s, O.f64_add, get(1), O.f64_convert_i32_s, O.f64_add, get(0), O.f64_sub], 'sum5');
  const n = 30;
  m.func([I32], Array(n).fill(I32), [], [Array.from({ length: n }, (_, i) => [get(0), i32(i), O.i32_mul])], 'thirty');
  const thirty = m.n[0] - 1;
  m.func([I32], [I32], [], [get(0), call(thirty), Array(n - 1).fill(O.i32_sub)], 'fold30');
  const e = m.make();
  same(e.swap(1, 2), [2, 1], 'two results');
  eq(e.use(10, 3), -7, 'two results used');
  same(e.block(4, 5), [4, 6], 'block with parameters');
  eq(e.loop(5), 15, 'loop with parameters');
  same(e.if(1), [1, 2n], 'if with two results');
  same(e.if(0), [3, 4n], 'if with two results');
  same(e.five(), [1, 2.5, -3n, 4, -0], 'five results');
  eq(e.sum5(), 1 + 2.5 - 3 + 4 - -0, 'five results used');
  same(e.thirty(3), Array.from({ length: n }, (_, i) => 3 * i), 'thirty results');
  let r = 29 * 2;
  for (let i = 28; i >= 0; i--) r = 2 * i - r;
  eq(e.fold30(2), r, 'thirty results used');
}

// code nobody reaches takes any types, and has no effect
{
  const m = new Mod();
  m.func([], [I32], [], [i32(1), O.return, O.i32_add, O.drop, O.f64_add, O.i32_trunc_f64_s], 'after');
  m.func([], [I32], [], [block(I32, i32(2), br(0), O.i64_eqz, O.select, O.i32_eqz)], 'br');
  m.func([I32], [I32], [], [get(0), iff(I32, O.unreachable, i32(3))], 'arm');
  m.func([], [], [], [O.unreachable], 'trap');
  m.func([], [I32], [], [loop(I32, i32(4)), block(undefined, i32(0), brIf(0), br(0), i32(9), O.drop)], 'plain');
  m.func([I32], [I32], [], [block(undefined, get(0), brIf(0), O.unreachable), i32(8)], 'guard');
  const e = m.make();
  eq(e.after(), 1);
  eq(e.br(), 2);
  eq(e.arm(0), 3);
  traps(() => e.arm(1), 'unreachable');
  traps(e.trap, 'unreachable');
  eq(e.plain(), 4);
  eq(e.guard(1), 8);
  traps(() => e.guard(0), 'unreachable');
}

// conditions that are constant, and branches that jump to the end of their own block
{
  const m = new Mod();
  m.func([I32], [I32], [I32], [i32(1), iff(undefined, [i32(5), set(1)], [i32(6), set(1)]), i32(0), iff(undefined, [i32(9), set(1)]), get(1)], 'c');
  m.func([I32], [I32], [], [block(I32, get(0), i32(1), brIf(0), O.drop, i32(77))], 'd');
  m.func([I32], [I32], [I32], [loop(undefined, get(1), i32(1), O.i32_add, tee(1), get(0), O.i32_lt_u, brIf(0)), get(1)], 'e');
  m.func([I32, I64, I64], [I64], [], [get(1), get(2), get(0), selectT(I64)], 's');
  const e = m.make();
  eq(e.c(0), 5);
  eq(e.d(3), 3);
  eq(e.e(10), 10);
  eq(e.e(0), 1);
  eq(e.s(1, 5n, 6n), 5n);
  eq(e.s(0, 5n, 6n), 6n);
}
done('control');
