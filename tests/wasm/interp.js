// What the interpreter can get wrong on its own: its table of jumps, and calls between interpreted and compiled functions.
import { Mod, O, I32, I64, F32, F64, FUNCREF, EXTERNREF, i32, i64, f64, get, set, tee, block, loop, iff, br, brIf, brTable, call, callInd,
  refIsNull } from './asm.js';
import { eq, same, traps, done } from './lib.js';

// jumps that leave values behind and take others along
{
  const m = new Mod(), two = { type: m.type([], [I32, I64]) }, pass = { type: m.type([I32, I32], [I32, I32]) };
  m.func([I32], [I32], [], [i32(100), block(I32, i32(1), i32(2), i32(3), get(0), brIf(0), O.drop, O.i32_add), O.i32_add], 'drop');
  m.func([I32], [I32, I64], [], [f64(9), O.drop, i32(7), O.drop, block(two, i64(5), O.drop, i32(1), i64(2), get(0), brIf(0), O.drop, i64(3))], 'pair');
  // a loop with parameters, which go back to its start over a value that is dropped
  m.func([I32], [I32, I32], [I32, I32], [i32(1), i32(1), loop(pass, set(2), set(1), i32(77), get(2), get(1), get(2), O.i32_add,
    get(0), i32(1), O.i32_sub, tee(0), brIf(0), set(2), set(1), O.drop, get(1), get(2))], 'spin');
  m.func([I32], [I32], [I32], [i32(50), loop(I32, i32(8), i32(9), get(1), i32(3), O.i32_add, tee(1), get(0), O.i32_lt_s, brIf(0), O.drop, O.drop, get(1)), O.i32_add], 'back');
  m.func([I32], [I32], [], [i32(1), i32(2), i32(3), block(undefined, block(undefined, block(undefined, get(0), brTable([0, 1], 2)), i32(10), O.return), i32(20), O.return),
    O.i32_add, O.i32_add], 'table');
  m.func([I32], [I32], [], [block(I32, block(I32, i32(7), i32(8), i32(9), get(0), brTable([0, 1, 2], 0)), i32(100), O.i32_add)], 'arity');
  m.func([I32], [I32], [], [get(0), iff(I32, [i32(1), get(0), i32(2), O.i32_eq, iff(undefined, [i32(22), O.return]), i32(3), O.i32_add],
    [i32(5), iff(undefined, [], [i32(1), O.drop]), i32(6)])], 'nested');
  // code nobody reaches has jumps as well
  m.func([I32], [I32], [], [block(I32, i32(4), br(0), block(undefined, br(0), brIf(0), brTable([0], 0)), iff(undefined, [i32(1), br(1)], [br(0)]), i32(5)),
    get(0), iff(undefined, [], [i32(9), O.return])], 'dead');
  const e = m.make();
  eq(e.drop(0), 103);
  eq(e.drop(1), 103);
  same(e.pair(0), [1, 3n]);
  same(e.pair(1), [1, 2n]);
  same(e.spin(5), [8, 13]);
  eq(e.back(10), 62);
  same([0, 1, 2, 3, -1].map(e.table), [10, 20, 6, 6, 6]);
  same([0, 1, 2, 3].map(e.arity), [109, 9, 9, 109]);
  same([0, 1, 2].map(e.nested), [6, 4, 22]);
  same([0, 1].map(e.dead), [9, 4]);
}

// locals start as zero, or null
{
  const m = new Mod();
  m.func([I32], [I32, I64, F32, F64, I32, I32, EXTERNREF], [I32, I64, F32, F64, FUNCREF, EXTERNREF, EXTERNREF],
    [get(1), get(2), get(3), get(4), get(5), refIsNull, get(6), refIsNull, get(7)], 'f');
  same(m.make().f(1), [0, 0n, 0, 0, 1, 1, null]);
}

// A module that is compiled function by function: `plain` is interpreted for its first calls, `looping` compiled at once. They call each other,
// directly and through a table, with more arguments than there are registers.
{
  const m = new Mod(), T = Array.from({ length: 24 }, (_, i) => [I32, F64, I64, F32][i % 4]), R = [I64, F32, I32, F64];
  const sig = m.type(T, R), n = T.length, first = m.n[0];
  const args = T.map((_, i) => get(i));
  const sum = [get(2), get(22), O.i64_add, get(3), get(23), O.f32_add, get(0), get(20), O.i32_add, get(1), get(21), O.f64_add];
  const plain = first, looping = first + 1;
  m.func(T, R, [], [get(0), O.i32_eqz, iff(undefined, [sum, O.return]), i32(-1), get(0), O.i32_add, set(0), args, call(looping)], 'plain');
  m.func(T, R, [], [loop(undefined, get(0), O.i32_eqz, iff(undefined, [sum, O.return])), i32(-1), get(0), O.i32_add, set(0), args, i32(0), callInd(sig)], 'looping');
  m.table(FUNCREF, 1);
  m.elem(i32(0), [plain]);
  for (let i = 0; i < 40; i++) m.func([I32], [I32], [], [get(0), Array.from({ length: 400 }, (_, k) => [i32(k * 1000), O.i32_xor])], `fill${i}`);
  m.func([], [I32], [], [i32(1), i32(0), O.i32_div_s], 'trap');
  m.func([], [I32], [], [loop(undefined, []), call(first + 42)], 'over');
  const e = m.make();
  for (let round = 0; round < 20; round++)
    for (const f of ['plain', 'looping'])
      for (const depth of [0, 1, 2, 5]) {
        const a = T.map((t, i) => (t === I64 ? BigInt(i) << 33n : i + 0.5 * (t !== I32)));
        a[0] = depth;
        same(e[f](...a), [a[2] + a[22], a[3] + a[23], a[20], a[1] + a[21]], `${f} ${depth}, ${n} arguments`);
      }
  for (let i = 0; i < 12; i++) {
    traps(e.trap, 'divide by zero');
    traps(e.over, 'divide by zero');
  }
}

// Code that outgrows the room it first gets, at each instruction of a pattern once: the copies of locals keep their operands.
{
  const m = new Mod(), P = Array(13).fill(I32);
  const empty = m.func([], [], [], []);
  for (let lead = 0; lead < 16; lead++) {
    const body = [Array.from({ length: lead }, () => call(empty))];
    for (let i = 0; i < 400; i++) body.push(call(empty), call(empty), call(empty), call(empty), get(i % 13), set((i * 5 + 1) % 13));
    m.func(P, P, [], [body, P.map((_, i) => get(i))], `f${lead}`);
  }
  const e = m.make(), want = P.map((_, i) => i + 1), start = want.slice();
  for (let i = 0; i < 400; i++) want[(i * 5 + 1) % 13] = want[i % 13];
  for (let lead = 0; lead < 16; lead++) same(e[`f${lead}`](...start), want, `long code, ${lead} calls in front`);
}
done('interp');
