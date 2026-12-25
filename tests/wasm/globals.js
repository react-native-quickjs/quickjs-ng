// Globals of all types, imported, exported, shared; constant expressions; the start function.
import { Mod, O, I32, I64, F32, F64, FUNCREF, EXTERNREF, i32, i64, f32, f64, get, gget, gset, call, refNull, refFunc, callInd, tset } from './asm.js';
import { eq, same, ok, throws, traps, done } from './lib.js';

const L = WebAssembly.LinkError, G = WebAssembly.Global;
{
  const m = new Mod(), all = [[I32, i32(-5), -5, 9], [I64, i64(-5), -5n, 1n << 40n], [F32, f32(1.5), 1.5, 0.25], [F64, f64(2.5), 2.5, 1e100]];
  for (const [t, c] of all) {
    const own = m.global(t, true, c), out = m.global(t, true, c, `g${t}`);
    m.global(t, false, c, `c${t}`);
    for (const [n, i] of [['own', own], ['out', out], ['con', own + 2]]) m.func([], [t], [], [gget(i)], `get_${n}${t}`);
    for (const [n, i] of [['own', own], ['out', out]]) m.func([t], [t], [], [get(0), gset(i), gget(i)], `set_${n}${t}`);
  }
  const e = m.make();
  for (const [t, , v, w] of all) {
    for (const n of ['own', 'out', 'con']) eq(e[`get_${n}${t}`](), v, `${n} ${t}`);
    eq(e[`g${t}`].value, v);
    eq(e[`c${t}`].value, v);
    for (const n of ['own', 'out']) {
      eq(e[`set_${n}${t}`](w), w);
      eq(e[`get_${n}${t}`](), w);
    }
    eq(e[`g${t}`].value, w, 'seen from outside');
    e[`g${t}`].value = v;
    eq(e[`get_out${t}`](), v, 'set from outside');
    eq(e[`get_own${t}`](), w, 'another one did not change');
    throws(() => { e[`c${t}`].value = v; }, TypeError);
    eq(e[`g${t}`].valueOf(), v);
  }
}

// an imported mutable global is one for all who have it
{
  const g = new G({ value: 'i64', mutable: true }, 7n), m = new Mod();
  const i = m.importGlobal('e', 'g', I64, true);
  m.func([], [], [], [gget(i), i64(1), O.i64_add, gset(i)], 'inc');
  m.export('g', 3, i);
  const mod = m.module(), a = new WebAssembly.Instance(mod, { e: { g } }).exports, b = new WebAssembly.Instance(mod, { e: a }).exports;
  a.inc();
  b.inc();
  eq(g.value, 9n);
  ok(a.g === g && b.g === g, 'the same object');
  g.value = 100n;
  b.inc();
  eq(a.g.value, 101n);
}

// imports of constants, and what does not fit
{
  const m = new Mod();
  const types = [['i', I32], ['l', I64], ['f', F32], ['d', F64], ['x', EXTERNREF], ['r', FUNCREF]];
  for (const [n, t] of types) m.importGlobal('e', n, t, false);
  types.forEach(([n, t], i) => { m.export(n, 3, i); m.func([], [t], [], [gget(i)], `get_${n}`); });
  const mod = m.module(), o = {}, good = { i: 3.7, l: 5n, f: 0.1, d: 0.1, x: o, r: null };
  const e = new WebAssembly.Instance(mod, { e: good }).exports;
  same([e.get_i(), e.get_l(), e.get_f(), e.get_d(), e.get_x(), e.get_r()], [3, 5n, Math.fround(0.1), 0.1, o, null]);
  same([e.i.value, e.l.value, e.x.value], [3, 5n, o]);
  const f = e.get_i;
  eq(new WebAssembly.Instance(mod, { e: { ...good, r: f, i: new G({ value: 'i32' }, 8) } }).exports.get_r(), f);
  for (const bad of [{ i: 5n }, { i: '5' }, { i: undefined }, { l: 5 }, { f: null }, { d: true }, { r: () => 1 }, { r: undefined },
    { i: new G({ value: 'i32', mutable: true }, 1) }, { i: new G({ value: 'f64' }, 1) }, { x: new G({ value: 'i32' }, 1) }])
    throws(() => new WebAssembly.Instance(mod, { e: { ...good, ...bad } }), L, 'Import #', JSON.stringify(Object.keys(bad)));
  const n = new Mod();
  n.importGlobal('e', 'g', I32, true);
  throws(() => n.make({ e: { g: 1 } }), L);
  throws(() => n.make({ e: { g: new G({ value: 'i32' }, 1) } }), L);
}

// constant expressions with arithmetic and other globals
{
  const m = new Mod(), a = m.importGlobal('e', 'a', I32, false), b = m.importGlobal('e', 'b', I64, false);
  m.global(I32, false, [gget(a), i32(3), O.i32_mul, i32(-4), O.i32_sub, gget(a), O.i32_add], 'x');
  m.global(I64, false, [i64(1), gget(b), O.i64_sub, i64(1n << 62n), O.i64_mul, gget(b), O.i64_add], 'y');
  m.global(I32, true, [gget(2), i32(1), O.i32_add], 'z');
  const e = m.make({ e: { a: 0x7fffffff, b: 3n } });
  eq(e.x.value, (Math.imul(0x7fffffff, 3) + 4 + 0x7fffffff) | 0);
  eq(e.y.value, BigInt.asIntN(64, -2n * (1n << 62n) + 3n));
  eq(e.z.value, (e.x.value + 1) | 0);
}

// references in globals
{
  const m = new Mod(), v = m.type([], [I32]);
  const f = m.func([], [I32], [], [i32(66)], 'f');
  const x = m.global(EXTERNREF, true, refNull(EXTERNREF), 'x'), y = m.global(EXTERNREF, true, refNull(EXTERNREF)), r = m.global(FUNCREF, true, refFunc(f), 'r');
  m.func([EXTERNREF], [EXTERNREF], [], [get(0), gset(x), gget(x), gset(y), gget(y)], 'both');
  m.func([], [EXTERNREF], [], [gget(y)], 'y');
  m.table(FUNCREF, 1);
  m.func([], [I32], [], [i32(0), gget(r), tset(0), i32(0), callInd(v)], 'go');
  const e = m.make();
  eq(e.x.value, null);
  const o = { a: 1 };
  eq(e.both(o), o);
  eq(e.x.value, o);
  e.x.value = 'other';
  eq(e.y(), o);
  eq(e.go(), 66);
  ok(e.r.value === e.f);
  e.r.value = null;
  traps(e.go, 'null function');
  throws(() => { e.r.value = () => 1; }, TypeError);
}

// the start function runs after the segments, before anybody has the exports; when it fails there is no instance
{
  const log = [], m = new Mod(), h = m.importFunc('e', 'h', [I32], []);
  m.memory(1);
  m.data(i32(0), [9]);
  m.start(m.func([], [], [], [i32(0), O.i32_load(), call(h)]));
  const mod = m.module();
  new WebAssembly.Instance(mod, { e: { h: x => log.push(x) } });
  same(log, [9]);
  throws(() => new WebAssembly.Instance(mod, { e: { h: () => { throw new SyntaxError('mine'); } } }), SyntaxError, 'mine');
  const n = new Mod();
  n.start(n.func([], [], [], [O.unreachable]));
  traps(() => n.make(), 'unreachable');
}
done('globals');
