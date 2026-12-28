// Exceptions: both forms of catching them, tags, the objects JavaScript sees, and what must not be caught.
import {
  Mod, O, I32, I64, F32, F64, FUNCREF, EXTERNREF, EXNREF, TAG, i32, i64, f32, f64, get, set, tee, gget, gset, block, loop, iff, br, brIf, call, callInd, rcall,
  refNull, refIsNull, refFunc, throwTag, throwRef, catchTag, catchTagRef, catchAll, catchAllRef, tryTable, tryOld, tryDelegate, rethrow, tget, tset, u32,
} from './asm.js';
import { eq, same, ok, throws, traps, invalid, done } from './lib.js';

const caught = f => { try { f(); } catch (e) { return e; } throw new Error('nothing was thrown'); };
// each function is called often enough to be compiled, when functions are
const often = (f, ...a) => { let r; for (let i = 0; i < 12; i++) r = f(...a); return r; };

// thrown in the function itself, and by one it calls, at any depth
for (const old of [false, true]) {
  const m = new Mod();
  const t = m.tag([I32, F64, I64, F32]), u = m.tag([]);
  const four = m.type([], [I32, F64, I64, F32]);
  const thrower = m.func([I32], [], [], [get(0), iff(undefined, [get(0), f64(2.5), i64(-7n), f32(1.5), throwTag(t)], throwTag(u))]);
  const deep = m.func([I32, I32], [], [], [get(1), O.i32_eqz, iff(undefined, [get(0), call(thrower)], [get(0), get(1), i32(1), O.i32_sub, call(1)])]);
  const sum = [set(3), set(2), set(1), set(0), get(0), O.f64_convert_i32_s, get(1), O.f64_add, get(2), O.f64_convert_i64_s, O.f64_add, get(3), O.f64_promote_f32, O.f64_add];
  // locals keep what they had when it was thrown: number 5 is 5. Number 0 says which exception, and number 6 how deep
  const body = old
    ? [tryOld(F64, [i32(5), set(5), get(0), get(6), call(deep), i32(6), set(5), f64(0)], [t, sum], [u, f64(-1)]), get(5), O.f64_convert_i32_s, f64(1000), O.f64_mul, O.f64_add]
    : [block(undefined, block({ type: four }, tryTable(undefined, [catchTag(t, 0), catchTag(u, 1)], i32(5), set(5), get(0), get(6), call(deep), i32(6), set(5)), f64(0), O.return), sum,
      get(5), O.f64_convert_i32_s, f64(1000), O.f64_mul, O.f64_add, O.return), f64(-1), get(5), O.f64_convert_i32_s, f64(1000), O.f64_mul, O.f64_add];
  m.func([I32, F64, I64, F32, F32, I32, I32], [F64], [], body, 'run');
  const e = m.make();
  for (const depth of [0, 1, 40]) {
    eq(often(e.run, 0, 0, 0n, 0, 0, 0, depth), 4999, `old ${old} depth ${depth}`);
    eq(often(e.run, 1, 0, 0n, 0, 0, 0, depth), 4998, `old ${old} depth ${depth} with values`);
  }
}

// the values arrive, whatever their types and however many there are
{
  const types = [I32, F64, I64, F32, EXTERNREF, FUNCREF], params = Array.from({ length: 40 }, (_, i) => types[i % 6]);
  const m = new Mod(), t = m.tag(params, 't'), list = m.type(params, params);
  const pass = params.map((_, i) => get(i));
  m.func(params, [], [], [pass, throwTag(t)], 'thrower');
  m.func(params, params, [], [block({ type: m.type([], params) }, tryTable(undefined, [catchTag(t, 0)], pass, call(0)), O.unreachable)], 'now');
  m.func(params, params, [], [tryOld({ type: m.type([], params) }, [pass, call(0), O.unreachable], [t, []])], 'then');
  let e;
  if (WebAssembly.validate(m.bytes())) e = m.make();
  const o = {}, args = params.map((p, i) => (p === I64 ? BigInt(i) : p === EXTERNREF ? (i % 4 ? o : `s${i}`) : p === FUNCREF ? (i % 4 ? null : e.now) : i + (p === I32 ? 0 : 0.5)));
  for (let k = 0; k < 10; k++) {
    same(e.now(...args), args, 'try_table');
    same(e.then(...args), args, 'try');
  }
  const x = caught(() => e.thrower(...args));
  ok(x instanceof WebAssembly.Exception, 'an exception object');
  ok(x.is(e.t), 'is');
  args.forEach((a, i) => eq(x.getArg(e.t, i), a, `getArg ${i}`));
  throws(() => x.getArg(e.t, 40), RangeError);
  eq(list >= 0, true);
}

// the first clause that matches; the innermost block that has one
{
  const m = new Mod(), a = m.tag([I32]), b = m.tag([I32]), c = m.tag([]);
  const pick = m.func([I32], [], [], [get(0), iff(undefined, [get(0), i32(1), O.i32_eq, iff(undefined, [i32(10), throwTag(a)], [get(0), i32(2), O.i32_eq, iff(undefined, [i32(20), throwTag(b)], throwTag(c))])])]);
  m.func([I32], [I32], [], [
    block(undefined, block(I32, tryTable(undefined, [catchTag(a, 0), catchAll(1)],
      block(I32, tryTable(undefined, [catchTag(b, 0)], get(0), call(pick)), i32(0), O.return), i32(1), O.i32_add, O.return), i32(0), O.return), i32(2), O.i32_add, O.return), i32(99)], 'now');
  m.func([I32], [I32], [], [
    tryOld(I32, [tryOld(I32, [get(0), call(pick), i32(0)], [b, [i32(1), O.i32_add]])], [a, [i32(2), O.i32_add]], [undefined, i32(99)])], 'then');
  const e = m.make();
  for (const f of [e.now, e.then]) same([0, 1, 2, 3].map(i => often(f, i)), [0, 12, 21, 99]);
}

// a loop that throws and catches every turn, with values that wait on the stack around it
{
  const m = new Mod(), t = m.tag([I32]);
  const thrower = m.func([I32], [], [], [get(0), i32(3), O.i32_and, O.i32_eqz, iff(undefined, []), get(0), throwTag(t)]);
  m.func([I32], [I32], [I32, I32], [
    loop(undefined, get(2), i32(7), O.i32_mul, block(I32, tryTable(undefined, [catchTag(t, 0)], get(1), call(thrower)), O.unreachable), O.i32_add, set(2),
      get(1), i32(1), O.i32_add, tee(1), get(0), O.i32_lt_u, brIf(0)), get(2)], 'now');
  m.func([I32], [I32], [I32, I32], [
    loop(undefined, get(2), i32(7), O.i32_mul, tryOld(I32, [get(1), call(thrower), O.unreachable], [t, []]), O.i32_add, set(2),
      get(1), i32(1), O.i32_add, tee(1), get(0), O.i32_lt_u, brIf(0)), get(2)], 'then');
  const e = m.make();
  let want = 0;
  for (let i = 0; i < 30000; i++) want = (Math.imul(want, 7) + i) | 0;
  eq(e.now(30000), want);
  eq(e.then(30000), want);
}

// clauses that go to a loop, and out of the function
{
  const m = new Mod(), t = m.tag([I32]);
  const thrower = m.func([I32], [], [], [get(0), iff(undefined, [get(0), throwTag(t)])]);
  m.func([I32], [I32], [], [get(0), loop({ type: m.type([I32], []) }, set(0), get(0), i32(1), O.i32_sub, set(0), tryTable(undefined, [catchTag(t, 0)], get(0), call(thrower))), get(0)], 'loop');
  m.func([I32], [I32], [], [tryTable(undefined, [catchTag(t, 0)], get(0), call(thrower)), i32(-1)], 'out');
  const e = m.make();
  eq(often(e.loop, 50), 0);
  eq(often(e.out, 50), 50);
  eq(often(e.out, 0), -1);
}

// exnref: null, in tables and globals, thrown again; the same object comes out
{
  const m = new Mod(), t = m.tag([I32], 't'), im = m.importFunc('m', 'f', [], []);
  m.table(EXNREF, 3);
  m.global(EXNREF, true, refNull(EXNREF));
  m.func([I32], [], [], [block(EXNREF, tryTable(undefined, [catchAllRef(0)], call(im)), O.return), get(0), iff({ type: m.type([EXNREF], [EXNREF]) }, [gset(0), i32(2), gget(0), tset(0), refNull(EXNREF), gset(0), i32(2), tget(0)], []), throwRef], 'again');
  m.func([], [], [], [refNull(EXNREF), throwRef], 'none');
  m.func([], [I32], [EXNREF], [get(0), refIsNull, gget(0), refIsNull, O.i32_add, i32(1), tget(0), refIsNull, O.i32_add], 'nulls');
  m.func([], [EXNREF], [], refNull(EXNREF), 'foreign');
  m.func([], [], [], [tryOld(undefined, call(im), [undefined, tryOld(undefined, [i32(3), throwTag(t)], [undefined, rethrow(1)])])], 'outer');
  let f;
  const e = m.make({ m: { f: () => f() } });
  eq(often(e.nulls), 3);
  traps(() => e.none(), 'null');
  throws(() => e.foreign(), TypeError);
  for (const v of [new WebAssembly.Exception(e.t, [5]), new Error('x'), null, undefined, 0, 'text', 1.5, {}, Symbol('s'), 10n ** 30n, NaN, false]) {
    f = () => { throw v; };
    for (let i = 0; i < 12; i++) {
      eq(caught(() => e.again(0)), v, 'thrown again');
      eq(caught(() => e.again(1)), v, 'by way of a global and a table');
      eq(caught(() => e.outer()), v, 'rethrow out of an inner handler');
    }
  }
  f = () => {};
  eq(e.again(0), undefined);
}

// JSTag: values of JavaScript have a tag as well
{
  const m = new Mod(), js = m.importTag('m', 'tag', [EXTERNREF]), im = m.importFunc('m', 'f', [], []);
  m.func([], [EXTERNREF], [], [tryTable(undefined, [catchTag(js, 0)], call(im)), refNull(EXTERNREF)], 'now');
  m.func([], [EXTERNREF], [], [tryOld(EXTERNREF, [call(im), refNull(EXTERNREF)], [js, []])], 'then');
  m.func([EXTERNREF], [], [], [get(0), throwTag(js)], 'raise');
  m.func([], [EXTERNREF, EXNREF], [], [tryTable(undefined, [catchTagRef(js, 0)], call(im)), refNull(EXTERNREF), refNull(EXNREF)]);
  m.func([], [], [], [call(4), throwRef], 'both');
  const own = m.tag([I32], 'own');
  let f;
  const e = m.make({ m: { tag: WebAssembly.JSTag, f: () => f() } });
  for (const v of [{}, null, 'a', 5, 5.25, undefined]) {
    f = () => { throw v; };
    eq(often(e.now), v);
    eq(often(e.then), v);
    eq(caught(() => e.raise(v)), v);
    eq(caught(() => e.both()), v);
  }
  const x = new WebAssembly.Exception(e.own, [1]);
  f = () => { throw x; };
  eq(caught(() => e.now()), x, 'an exception of a module has its own tag');
  throws(() => new WebAssembly.Exception(WebAssembly.JSTag, [1]), TypeError);
  eq(own, 1);
}

// traps are not caught, nor is running out of stack
{
  const m = new Mod(), t = m.tag([]);
  m.memory(1);
  const kinds = [O.unreachable, [i32(1), i32(0), O.i32_div_s, O.drop], [i32(-1), O.i32_load(), O.drop], [refNull(EXNREF), throwRef]];
  kinds.forEach((k, i) => m.func([], [], [], k));
  kinds.forEach((k, i) => m.func([], [], [], [tryTable(undefined, [catchAll(0)], k), tryTable(undefined, [catchAll(0)], call(i))], `now${i}`));
  kinds.forEach((k, i) => m.func([], [], [], [tryOld(undefined, call(i), [undefined, []])], `then${i}`));
  m.func([], [], [], [tryOld(undefined, [i32(1), O.drop])], 'noHandler');
  const inf = m.n[0];
  m.func([], [], [], call(inf));
  m.func([], [], [], [tryTable(undefined, [catchAll(0)], call(inf))], 'deep');
  const e = m.make();
  kinds.forEach((_, i) => { for (let k = 0; k < 10; k++) { traps(() => e[`now${i}`]()); traps(() => e[`then${i}`]()); } });
  throws(() => e.deep(), RangeError);
  eq(often(e.noHandler), undefined);
  eq(t, 0);
}

// also when they come back through JavaScript; but an error the program made is one like any other
{
  const m = new Mod(), im = m.importFunc('m', 'f', [], []);
  m.func([], [], [], O.unreachable, 'trap');
  m.func([], [], [], call(m.n[0]), 'deep');
  m.func([], [I32], [], [block(undefined, tryTable(undefined, [catchAll(0)], call(im), i32(0), O.return)), i32(1)], 'now');
  m.func([], [I32], [], [tryOld(I32, [call(im), i32(0)], [undefined, i32(1)])], 'then');
  let f;
  const e = m.make({ m: { f: () => f() } });
  for (const n of ['now', 'then'])
    for (let i = 0; i < 10; i++) {
      f = () => e.trap();
      traps(() => e[n](), 'unreachable');
      f = () => { try { e.trap(); } catch (x) { throw x; } };
      traps(() => e[n](), 'unreachable');
      f = () => e.deep();
      throws(() => e[n](), RangeError);
      f = () => { const r = () => r() + 1; r(); };
      throws(() => e[n](), RangeError);
      f = () => { throw new WebAssembly.RuntimeError('x'); };
      eq(e[n](), 1);
    }
}

// through JavaScript in the middle, and through functions of another instance
{
  const a = new Mod(), t = a.tag([I32], 't');
  a.func([I32], [], [], [get(0), throwTag(t)], 'thrower');
  const ea = a.make();
  const m = new Mod(), it = m.importTag('m', 't', [I32]), direct = m.importFunc('m', 'direct', [I32], []), viaJs = m.importFunc('m', 'js', [I32], []), back = m.importFunc('m', 'back', [I32], []);
  const own = m.tag([I32]);
  for (const [n, f] of [['direct', direct], ['js', viaJs], ['back', back]]) {
    m.func([I32], [I32], [], [block(I32, tryTable(undefined, [catchTag(own, 0), catchTag(it, 0)], get(0), call(f)), i32(-1)), i32(100), O.i32_add], n);
    m.func([I32], [I32], [], [tryOld(I32, [get(0), call(f), i32(-1)], [own, [O.drop, i32(-2)]], [it, []]), i32(100), O.i32_add], `${n}Old`);
  }
  m.func([I32], [], [], [get(0), call(direct)], 'through');
  m.table(FUNCREF, 1);
  m.elem(i32(0), [direct]);
  m.func([I32], [I32], [], [tryTable(undefined, [catchTag(it, 0)], get(0), i32(0), callInd(m.type([I32], []))), i32(-1)], 'indirect');
  // a call that returns for its function is outside of its blocks
  m.func([I32], [], [], [tryTable(undefined, [catchAll(0)], get(0), rcall(direct))], 'tail');
  m.func([I32], [I32], [], [tryTable(undefined, [catchTag(it, 0)], get(0), call(m.n[0] - 1)), i32(-1)], 'aroundTail');
  let e;
  e = m.make({ m: { t: ea.t, direct: ea.thrower, js: v => ea.thrower(v), back: v => e.through(v) } });
  for (const n of ['direct', 'js', 'back']) for (const o of ['', 'Old']) eq(often(e[n + o], 7), 107, n + o);
  eq(often(e.indirect, 3), 3);
  eq(often(e.aroundTail, 4), 4);
  for (let i = 0; i < 12; i++) eq(caught(() => e.tail(9)).getArg(ea.t, 0), 9);
  // two instances have different tags
  const eb = a.make();
  ok(!caught(() => eb.thrower(1)).is(ea.t));
}

// delegate: to a block, past handlers, and out of the function
{
  const m = new Mod(), t = m.tag([I32]), th = m.func([I32], [], [], [get(0), throwTag(t)]);
  m.func([], [I32], [], [
    tryOld(I32, [block(I32, tryOld(I32, [tryDelegate(I32, [i32(5), call(th), i32(0)], 1)], [t, [O.drop, i32(-1)]]))], [t, [i32(1), O.i32_add]])], 'past');
  m.func([], [I32], [], [
    tryOld(I32, [tryOld(I32, [tryDelegate(I32, [i32(5), call(th), i32(0)], 0)], [t, [i32(2), O.i32_add]])], [t, [i32(1), O.i32_add]])], 'near');
  m.func([], [], [], [tryOld(undefined, [tryDelegate(undefined, [i32(6), call(th)], 1)], [t, O.drop])], 'out');
  m.func([], [I32], [], [tryDelegate(I32, i32(8), 0)], 'quiet');
  // from a handler: the try it belongs to is over
  m.func([], [I32], [], [tryOld(I32, [tryOld(I32, [i32(1), call(th), i32(0)], [t, [O.drop, tryDelegate(I32, [i32(1), call(th), i32(0)], 0)]])], [t, [i32(50), O.i32_add]])], 'handler');
  const e = m.make();
  eq(often(e.past), 6);
  eq(often(e.near), 7);
  ok(caught(() => e.out()) instanceof WebAssembly.Exception);
  eq(often(e.quiet), 8);
}

// globals and memory have what was written before the throw
{
  const m = new Mod(), t = m.tag([]);
  m.memory(1);
  m.global(I32, true, i32(0), 'g');
  const w = m.func([I32], [], [], [i32(8), get(0), O.i32_store(), get(0), gset(0), throwTag(t)]);
  m.func([I32], [I32], [], [block(undefined, tryTable(undefined, [catchAll(0)], get(0), call(w))), i32(8), O.i32_load(), gget(0), O.i32_add], 'now');
  const e = m.make();
  eq(often(e.now, 21), 42);
}

// the interface
{
  const T = new WebAssembly.Tag({ parameters: ['i32', 'externref', 'i64'] }), o = {};
  const x = new WebAssembly.Exception(T, [1.9, o, 5n]);
  same([x.getArg(T, 0), x.getArg(T, 1), x.getArg(T, 2)], [1, o, 5n]);
  eq(String(T), '[object WebAssembly.Tag]');
  eq(Object.prototype.toString.call(x), '[object WebAssembly.Exception]');
  eq(x.is(T), true);
  eq(x.is(new WebAssembly.Tag({ parameters: ['i32', 'externref', 'i64'] })), false);
  throws(() => new WebAssembly.Tag(), TypeError);
  throws(() => new WebAssembly.Tag({}), TypeError);
  throws(() => new WebAssembly.Tag({ parameters: ['i33'] }), TypeError);
  throws(() => new WebAssembly.Exception(T, [1]), TypeError);
  throws(() => new WebAssembly.Exception({}, []), TypeError);
  throws(() => new WebAssembly.Exception(T, [1, 2, 3]), TypeError);
  throws(() => x.getArg(new WebAssembly.Tag({ parameters: [] }), 0), TypeError);
  throws(() => WebAssembly.Exception.prototype.is.call({}, T), TypeError);
  // a value that goes around in a circle
  for (let i = 0; i < 100; i++) { const c = {}; c.x = new WebAssembly.Exception(T, [1, c, 2n]); }
  const m = new Mod();
  m.importTag('m', 't', [I32]);
  m.export('t', TAG, 0);
  m.tag([I32], 'u');
  const M = m.module(), t = new WebAssembly.Tag({ parameters: ['i32'] });
  eq(JSON.stringify(WebAssembly.Module.exports(M)), '[{"name":"t","kind":"tag"},{"name":"u","kind":"tag"}]');
  eq(JSON.stringify(WebAssembly.Module.imports(M)), '[{"module":"m","name":"t","kind":"tag"}]');
  const e = new WebAssembly.Instance(M, { m: { t } }).exports;
  eq(e.t, t, 'the same object');
  eq(e.u === e.t, false);
  throws(() => new WebAssembly.Instance(M, { m: { t: T } }), WebAssembly.LinkError, 'does not match');
  throws(() => new WebAssembly.Instance(M, { m: { t: 1 } }), WebAssembly.LinkError, 'Tag');
}

// what is no module
{
  const bad = (code, text, results = [], params = []) => {
    const m = new Mod();
    m.tag([I32]);
    m.tag([]);
    m.func(params, results, [], code);
    invalid(m, text, text);
  };
  const MIS = 'type mismatch';
  bad(throwTag(0), MIS);
  bad([i64(1), throwTag(0)], MIS);
  bad(throwTag(2), 'unknown tag');
  bad([i32(0), throwRef], MIS);
  bad(tryTable(undefined, [catchTag(0, 0)]), MIS);
  bad(tryTable(undefined, [catchTag(1, 1)]), 'unknown label');
  bad(tryTable(undefined, [catchTag(9, 0)]), 'unknown tag');
  bad(tryTable(undefined, [catchAllRef(0)]), MIS);
  bad(tryTable(undefined, [[7, 0]]), 'malformed catch');
  bad([block(EXNREF, tryTable(undefined, [catchAll(0)]), refNull(EXNREF)), O.drop], MIS);
  bad(rethrow(0), 'rethrow');
  bad(rethrow(9), 'unknown label');
  bad(tryOld(undefined, rethrow(0), [undefined, []]), 'rethrow');
  bad(block(undefined, [0x19]), 'catch must follow');
  bad([0x06, 0x40, 0x19, 0x19, 0x0b], 'catch must follow');
  bad([0x06, 0x40, 0x19, 0x18, 0, 0x0b], 'delegate must follow');
  bad(tryDelegate(undefined, [], 7), 'unknown label');
  bad(tryOld(I32, i32(1), [1, []]), MIS, [I32]);
  bad(tryOld(I32, i64(1), [1, i32(0)]), MIS, [I32]);
  const m = new Mod();
  m.tags.push([0, u32(m.type([], [I32]))]);
  invalid(m, 'no results');
  const n = new Mod();
  n.tags.push([1, 0]);
  n.type([], []);
  invalid(n, 'tag attribute');
}

// a tag has a type, and not only parameters: types that were defined together are others than the same ones on their own
{
  const both = [{ params: [I32] }, { params: [I32] }];
  const use = (group, type) => {
    const m = new Mod();
    if (group) m.rec(both);
    else m.type([I32], []);
    m.import('m', 't', TAG, [0, u32(type)]);
    return m;
  };
  const load = (group, type, t) => new WebAssembly.Instance(new WebAssembly.Module(use(group, type).bytes()), { m: { t } });
  const out = new Mod();
  out.rec(both);
  out.tags.push([0, u32(0)]);
  out.exports.push([[1, 116], TAG, 0]);
  const t = new WebAssembly.Instance(new WebAssembly.Module(out.bytes())).exports.t, own = new WebAssembly.Tag({ parameters: ['i32'] });
  load(true, 0, t);
  throws(() => load(true, 1, t), WebAssembly.LinkError, 'tag');
  throws(() => load(false, 0, t), WebAssembly.LinkError, 'tag');
  load(false, 0, own);
  throws(() => load(true, 0, own), WebAssembly.LinkError, 'tag');
  throws(() => new WebAssembly.Tag({ parameters: ['i32\0'] }), TypeError);
}
// the error of a trap and that of a full stack say where they come from
{
  const m = new Mod();
  m.func([], [], [], [O.unreachable], 'f');
  const { f } = m.make();
  function calls() { f(); }
  const e = traps(calls, 'unreachable');
  ok(typeof e.stack === 'string' && e.stack.includes('calls'), 'stack of a trap');
  function deep() { deep(); }
  const full = throws(deep, RangeError);
  ok(typeof full.stack === 'string' && full.stack.includes('deep'), 'stack of a full stack');
}
done('exceptions');
