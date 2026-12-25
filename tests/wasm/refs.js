// References and the collector: values that only compiled code has, cycles between JavaScript and modules, long runs.
import { Mod, O, I32, EXTERNREF, FUNCREF, i32, get, set, tee, call, gget, gset, tset, loop, brIf, refNull, refIsNull, refFunc, callInd, selectT } from './asm.js';
import { eq, ok, same, throws, done } from './lib.js';

const gc = globalThis.gc ?? (() => {});

// an external reference is any value, and stays the same one
{
  const m = new Mod();
  m.func([EXTERNREF], [EXTERNREF], [], [get(0)], 'id');
  m.func([EXTERNREF], [I32], [], [get(0), refIsNull], 'isnull');
  m.func([], [EXTERNREF], [], [refNull(EXTERNREF)], 'nil');
  m.func([EXTERNREF, EXTERNREF, I32], [EXTERNREF], [], [get(0), get(1), get(2), selectT(EXTERNREF)], 'pick');
  m.func([EXTERNREF, I32], [EXTERNREF, I32, EXTERNREF], [EXTERNREF], [get(0), get(1), get(2)], 'many');
  m.func([FUNCREF], [FUNCREF], [], [get(0)], 'fid');
  const e = m.make(), o = {}, big = 12345678901234567890n;
  for (const v of [o, null, undefined, 0, -0, 1.5, NaN, 'text', big, Symbol.iterator, true, () => 1, [1], 2 ** 40]) {
    eq(e.id(v), v, 'externref');
    eq(e.isnull(v), +(v === null), 'ref.is_null');
  }
  eq(e.id(), undefined);
  eq(e.nil(), null);
  eq(e.pick(o, 1, 1), o);
  eq(e.pick(o, 1, 0), 1);
  same(e.many(o, 4), [o, 4, null], 'references among results');
  ok(e.fid(e.id) === e.id);
  eq(e.fid(null), null);
  throws(() => e.fid(() => 1), TypeError);
}

// a value lives in a local of compiled code alone, while the program makes garbage and the collector runs
{
  const m = new Mod();
  const make = m.importFunc('e', 'make', [I32], [EXTERNREF]), use = m.importFunc('e', 'use', [EXTERNREF, I32], []), churn = m.importFunc('e', 'churn', [], []);
  const g = m.global(EXTERNREF, true, refNull(EXTERNREF)), t = m.table(EXTERNREF, 4);
  m.func([I32], [], [EXTERNREF, EXTERNREF, EXTERNREF], [
    loop(undefined, get(0), call(make), set(1), i32(-1), call(make), set(2), i32(-2), call(make), gset(g), gget(g), set(3), refNull(EXTERNREF), gset(g),
      i32(1), get(2), tset(t), i32(1), refNull(EXTERNREF), tset(t), call(churn), get(1), get(0), call(use), get(2), i32(-1), call(use), get(3), i32(-2), call(use),
      get(0), i32(1), O.i32_sub, tee(0), brIf(0))], 'run');
  let n = 0;
  const e = m.make({ e: {
    make: i => ({ i, s: `value ${i}`, a: [i] }),
    use: (o, i) => { eq(o.i, i); eq(o.s, `value ${i}`); eq(o.a[0], i); n++; },
    churn: () => { const a = []; for (let i = 0; i < 50; i++) a.push({ i, s: 'x' + i, a: [i] }); if (n % 60 === 0) gc(); },
  } });
  e.run(3000);
  eq(n, 9000);
}

// a run that never comes back, and lets go of all it saw: memory has to stay flat, and the values in use good
{
  const m = new Mod();
  const make = m.importFunc('e', 'make', [I32], [EXTERNREF]), use = m.importFunc('e', 'use', [EXTERNREF, I32], [I32]);
  m.func([I32], [I32], [EXTERNREF, I32], [i32(7), call(make), set(1),
    loop(undefined, get(0), call(make), get(0), call(use), get(2), O.i32_add, set(2), get(0), i32(1), O.i32_sub, tee(0), brIf(0)),
    get(1), i32(7), call(use), get(2), O.i32_add], 'run');
  const e = m.make({ e: { make: i => ({ i, p: new Array(20).fill(i) }), use: (o, i) => { if (o.p[19] !== i) throw new Error(`lost ${i}`); return 1; } } });
  eq(e.run(100000), 100001);
}

// cycles: an import that holds the exports, a table that holds a function of the instance, a value that holds the memory
{
  const alive = [];
  const cycle = () => {
    const m = new Mod(), f = m.importFunc('e', 'f', [], []);
    m.memory(1, 1, 'mem');
    m.table(EXTERNREF, 1, 1, 'x');
    m.global(EXTERNREF, true, refNull(EXTERNREF), 'g');
    m.func([], [], [], [call(f)], 'run');
    m.table(FUNCREF, 1, 1, 'fs');
    const env = {};
    env.f = () => env.exports;
    env.exports = m.make({ e: env });
    env.exports.x.set(0, env);
    env.exports.g.value = env.exports.fs;
    env.exports.fs.set(0, env.exports.run);
    env.exports.run();
    alive.push(new WeakRef(env.exports.mem));
  };
  for (let i = 0; i < 40; i++) cycle();
  later(() => {
    gc();
    if (globalThis.gc) ok(alive.filter(r => r.deref() !== undefined).length < 5, 'cycles through modules are collected');
    done('refs');
  });
}
// WeakRef keeps what it was made for until the current job is over
function later(f) { Promise.resolve().then(() => Promise.resolve()).then(f); }

// what an instance needs stays while one of its functions does
{
  const one = () => {
    const m = new Mod();
    m.memory(1);
    const g = m.global(I32, true, i32(5));
    m.func([I32], [I32], [], [gget(g), get(0), O.i32_add, gset(g), i32(100), gget(g), O.i32_store(), i32(100), O.i32_load()], 'add');
    return m.make().add;
  };
  const f = one();
  gc();
  for (let i = 0; i < 100; i++) one();
  gc();
  eq(f(1), 6);
  eq(f(2), 8);
}

// a function takes itself out of the table it was called through, and goes on
{
  const m = new Mod();
  const cut = m.importFunc('e', 'cut', [], []);
  m.importTable('e', 't', FUNCREF, 1);
  const f = m.func([], [I32], [], [i32(3), call(cut), i32(4), O.i32_add], undefined);
  m.func([], [], [], [i32(0), refFunc(f), tset(0)], 'put');
  m.elemDeclared([f]);
  const t = new WebAssembly.Table({ element: 'anyfunc', initial: 1 });
  (() => { m.make({ e: { t, cut: () => { t.set(0, null); gc(); } } }).put(); })();
  gc();
  const n = new Mod();
  n.importTable('e', 't', FUNCREF, 1);
  n.func([], [I32], [], [i32(0), callInd(n.type([], [I32]))], 'go');
  eq(n.make({ e: { t } }).go(), 7);
  eq(t.get(0), null);
}
