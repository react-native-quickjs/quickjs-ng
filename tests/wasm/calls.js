// Calls: every way arguments travel, deep recursion, imported functions, exceptions, functions of other instances.
import { Mod, O, I32, I64, F32, F64, FUNCREF, i32, i64, f64, get, set, call, callInd, iff, loop, tee, brIf } from './asm.js';
import { eq, same, ok, throws, done } from './lib.js';

// arguments of all types, more than there are registers, in both directions
{
  const T = [I32, F64, I64, F32], N = 28;
  const params = Array.from({ length: N }, (_, i) => T[(i * 7 + (i >> 2)) % 4]);
  const vals = params.map((t, i) => (t === I64 ? BigInt(i) * 0x100000001n - 5n : t === I32 ? i * 1000 - 7 : i + 0.5));
  const m = new Mod(), seen = [];
  const h = m.importFunc('e', 'h', params, [I32]);
  const back = m.func(params, params, [], params.map((_, i) => get(i)), 'back');
  m.func(params, [I32], [], [params.map((_, i) => get(i)), call(h)], 'out');
  m.func(params, params, [], [params.map((_, i) => get(i)), call(back)], 'twice');
  m.func([...params].reverse(), params, [], [params.map((_, i) => get(N - 1 - i)), call(back)], 'mirror');
  params.forEach((t, k) => m.func(params, [t], [], [get(k)], `p${k}`));
  const e = m.make({ e: { h: (...a) => { seen.push(a); return a.length; } } });
  same(e.back(...vals), vals, 'back');
  same(e.twice(...vals), vals, 'twice');
  same(e.mirror(...[...vals].reverse()), vals, 'mirror');
  eq(e.out(...vals), N);
  same(seen[0], vals, 'an import sees its arguments');
  params.forEach((_, k) => eq(e[`p${k}`](...vals), vals[k], `parameter ${k}`));
}

// arguments from JavaScript are converted; missing ones too
{
  const m = new Mod();
  m.func([I32], [I32], [], [get(0)], 'i');
  m.func([I64], [I64], [], [get(0)], 'l');
  m.func([F32], [F32], [], [get(0)], 'f');
  m.func([F64], [F64], [], [get(0)], 'd');
  const e = m.make();
  same([e.i(), e.i('12'), e.i(3.9), e.i(-3.9), e.i(4294967297), e.i(NaN), e.i(null), e.i({ valueOf: () => 8 })], [0, 12, 3, -3, 1, 0, 0, 8]);
  same([e.l(5n), e.l(1n << 64n), e.l(1n << 63n), e.l(true), e.l('17')], [5n, 0n, -(1n << 63n), 1n, 17n]);
  throws(() => e.l(1), TypeError);
  throws(() => e.l(), TypeError);
  throws(() => e.i(1n), TypeError);
  throws(() => e.i(Symbol()), TypeError);
  same([e.f(0.1), e.f(1e60), e.d(0.1), e.d(), e.d('x')], [Math.fround(0.1), Infinity, 0.1, NaN, NaN]);
  eq(e.i.length, 1);
  eq(typeof e.i, 'function');
  eq(e.i.name, '0');
  ok(e.i instanceof Function);
  throws(() => new e.i(1), TypeError);
  eq(e.i.call(null, 5), 5);
  eq([1, 2, 3].map(e.d).join(), '1,2,3');
}

// results of imports are converted, and several of them come from anything that can be iterated
{
  const m = new Mod();
  let r;
  const f = () => r;
  const a = m.importFunc('e', 'f', [], [I32]), b = m.importFunc('e', 'f', [], [I64]), c = m.importFunc('e', 'f', [], [I32, F64, I64]), d = m.importFunc('e', 'f', [], []);
  m.func([], [I32], [], [call(a)], 'a');
  m.func([], [I64], [], [call(b)], 'b');
  m.func([], [I32, F64, I64], [], [call(c)], 'c');
  m.func([], [], [], [call(d)], 'd');
  const e = m.make({ e: { f } });
  r = '7'; eq(e.a(), 7);
  r = undefined; eq(e.a(), 0);
  eq(e.d(), undefined);
  r = 5; throws(e.b, TypeError);
  r = 5n; eq(e.b(), 5n);
  r = [1, 2, 3n]; same(e.c(), [1, 2, 3n]);
  r = new Set([4, 5, 6n]); same(e.c(), [4, 5, 6n]);
  r = [1, 2]; throws(e.c, TypeError);
  r = 9; throws(e.c, TypeError);
  r = 1; eq(e.d(), undefined, 'a result nobody wants');
}

// exceptions go through frames of compiled code and back; what was before it stays usable
{
  const m = new Mod();
  const t = m.importFunc('e', 't', [I32], [I32]), v = m.type([I32], [I32]);
  m.table(FUNCREF, 1);
  m.memory(1, 1, 'mem');
  const deep = m.n[0];
  m.func([I32, I32], [I32], [F64], [f64(1.5), set(2), get(0), O.i32_eqz, iff(I32, [get(1), call(t)], [get(0), i32(1), O.i32_sub, get(1), call(deep)]),
    get(2), O.i32_trunc_f64_s, O.i32_add], 'deep');
  m.elem(i32(0), [t]);
  m.func([I32], [I32], [], [get(0), i32(0), callInd(v)], 'ind');
  m.func([I32], [I32], [], [i32(0), i32(5), O.i32_store(), get(0), call(t), i32(0), i32(6), O.i32_store()], 'store');
  let e;
  class Mine extends Error {}
  const imp = x => {
    if (x === 1) throw new Mine('one');
    if (x === 2) throw 'text';
    if (x === 3) return e.deep(10, 1);
    if (x === 4) try { return e.deep(5, 1); } catch { return 100; }
    if (x === 5) return e.deep(3, 6);
    return x;
  };
  e = m.make({ e: { t: imp } });
  eq(e.deep(10, 0), 11);
  throws(() => e.deep(10, 1), Mine, 'one');
  throws(() => e.deep(0, 1), Mine, 'one');
  throws(() => e.deep(2, 3), Mine, 'one', 'through two activations');
  eq(e.deep(2, 4), 103, 'an exception caught in the middle');
  eq(e.deep(1, 5), 6 + 4 + 2);
  let got;
  try { e.deep(3, 2); } catch (x) { got = x; }
  eq(got, 'text');
  eq(e.ind(8), 8);
  throws(() => e.ind(1), Mine);
  throws(() => e.store(1), Mine);
  eq(new Int32Array(e.mem.buffer)[0], 5, 'what came before the exception is done, and nothing after it');
  eq(e.store(9), 9);
  for (let i = 0; i < 2000; i++) throws(() => e.deep(3, 1), Mine);
}

// endless recursion ends with a RangeError, again and again
{
  const m = new Mod(), self = m.importFunc('e', 'f', [I32], [I32]);
  const f = m.n[0];
  m.func([I32], [I32], [], [get(0), i32(1), O.i32_add, call(f), i32(1), O.i32_add], 'f');
  m.func([I32], [I32], [], [get(0), call(self), i32(1), O.i32_add], 'g');
  const big = m.n[0];
  m.func([F64], [F64], Array(200).fill(F64), [Array.from({ length: 200 }, (_, i) => [get(0), f64(i), O.f64_mul, set(i + 1)]), get(0), call(big),
    Array.from({ length: 200 }, (_, i) => [get(i + 1), O.f64_add])], 'big');
  let e;
  e = m.make({ e: { f: x => e.g(x + 1) } });
  for (let i = 0; i < 5; i++) {
    throws(() => e.f(0), RangeError, 'stack');
    throws(() => e.g(0), RangeError, 'stack');
    throws(() => e.big(1), RangeError, 'stack');
  }
}

// functions of another instance: imported as they are, called with their own memory
{
  const m = new Mod();
  m.memory(1);
  m.func([I32], [], [], [i32(0), get(0), O.i32_store()], 'set');
  m.func([], [I32], [], [i32(0), O.i32_load()], 'get');
  m.func([I32, I64, F64], [F64, I64], [], [get(0), O.f64_convert_i32_s, get(2), O.f64_add, get(1)], 'mix');
  const a = m.make(), n = new Mod();
  const s = n.importFunc('a', 'set', [I32], []), g = n.importFunc('a', 'get', [], [I32]), x = n.importFunc('a', 'mix', [I32, I64, F64], [F64, I64]);
  n.memory(1);
  n.func([I32], [I32], [], [i32(0), i32(-1), O.i32_store(), get(0), call(s), call(g), i32(0), O.i32_load(), O.i32_add], 'f');
  n.func([], [F64, I64], [], [i32(3), i64(4), f64(0.25), call(x)], 'mix');
  n.export('get', 0, g);
  n.table(FUNCREF, 3, 3, 'tab');
  n.elem(i32(0), [s, g]);
  n.func([], [I32], [], [i32(1), callInd(n.type([], [I32]))], 'ind');
  const b = n.make({ a });
  eq(b.f(50), 49);
  same(b.mix(), [3.25, 4n]);
  ok(b.get === a.get, 'an imported function that is exported again');
  ok(b.tab.get(1) === a.get, 'and in a table');
  eq(b.ind(), 50);
  const k = new Mod();
  k.importFunc('a', 'get', [], [I64]);
  throws(() => k.make({ a }), WebAssembly.LinkError);
}

// a function of JavaScript that a module exports again is a function of the module
{
  const m = new Mod(), f = m.importFunc('e', 'f', [I32], [I32]);
  m.export('f', 0, f);
  const js = x => x * 2.5, e = m.make({ e: { f: js } });
  ok(e.f !== js);
  eq(e.f('3'), 7, 'converted on the way in and out');
  const n = new Mod(), g = n.importFunc('e', 'f', [I32], [I32]);
  n.func([I32], [I32], [], [get(0), call(g)], 'g');
  eq(n.make({ e }).g(3), 7);
}

// a loop of calls keeps values over them in registers of every kind
{
  const m = new Mod();
  const h = m.importFunc('e', 'h', [I32], [I32]);
  const add = m.func([I32, F64], [F64], [], [get(1), get(0), O.f64_convert_i32_s, O.f64_add]);
  m.func([I32], [F64], [I32, F64, I64, F64], [f64(0.5), set(4), loop(undefined, get(1), get(2), call(add), set(2), get(3), get(1), O.i64_extend_i32_s, O.i64_add, set(3),
    get(4), get(1), call(h), O.f64_convert_i32_s, O.f64_add, set(4), get(1), i32(1), O.i32_add, tee(1), get(0), O.i32_lt_s, brIf(0)),
    get(2), get(3), O.f64_convert_i64_s, O.f64_add, get(4), O.f64_add], 'f');
  const e = m.make({ e: { h: x => x } });
  eq(e.f(1000), 3 * 499500 + 0.5);
}
done('calls');
