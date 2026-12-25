// References to functions of a known type: call_ref, null and what cannot be null, groups of types, subtypes. Node says the same to all of it.
import {
  Mod, O, I32, I64, F64, FUNCREF, EXTERNREF, NOFUNC, NOEXTERN, V128, i32, i64, f64, get, set, tee, gget, gset, tget, tset, block, loop, iff, br, brIf, call, callInd,
  refNull, refIsNull, refFunc, ref, refOrNull, nullOf, callRef, rcallRef, refAsNonNull, brOnNull, brOnNonNull, selectT, tryOld, u32, vec, tabFill, tabGrow, GLOBAL, FUNC,
} from './asm.js';
import { eq, ok, throws, done } from './lib.js';

const node = globalThis.process?.versions?.node !== undefined;
const often = (f, ...a) => { let r; for (let i = 0; i < 12; i++) r = f(...a); return r; };
const traps = f => { for (let i = 0; i < 12; i++) throws(f, WebAssembly.RuntimeError); };
const valid = (m, want, what) => eq(WebAssembly.validate(m.bytes()), want, what);

// call_ref: functions of the module, of another one and of JavaScript, null, and arguments in registers and on the stack
{
  const m = new Mod(), ii = m.type([I32], [I32]);
  const js = m.importFunc('m', 'js', [I32], [I32]);
  const inc = m.func([I32], [I32], [], [get(0), i32(1), O.i32_add], 'inc');
  const dbl = m.func([I32], [I32], [], [get(0), i32(2), O.i32_mul], 'dbl');
  m.elemDeclared([js, inc, dbl]);
  m.func([I32, refOrNull(ii)], [I32], [], [get(0), get(1), callRef(ii)], 'by');
  m.func([I32, refOrNull(ii)], [I32], [], [get(0), get(1), rcallRef(ii)], 'tailBy');
  m.func([I32, I32], [I32], [], [get(0), get(1), iff(ref(ii), refFunc(inc), refFunc(dbl)), callRef(ii)], 'one');
  m.func([I32], [I32], [], [get(0), refFunc(js), callRef(ii)], 'viaJs');
  m.func([I32], [I32], [], [get(0), refFunc(inc), callRef(ii), refFunc(dbl), rcallRef(ii)], 'known');
  m.func([I32], [I32], [], [get(0), nullOf(ii), callRef(ii)], 'none');
  m.func([I32], [refOrNull(ii)], [], [get(0), iff(refOrNull(ii), refFunc(inc), nullOf(ii))], 'give');
  // a sum over two functions, in a loop
  m.func([I32, ref(ii), ref(ii)], [I32], [I32], [loop(undefined, get(3), get(0), get(1), callRef(ii), O.i32_add, get(0), get(2), callRef(ii), O.i32_add, set(3),
    get(0), i32(1), O.i32_sub, tee(0), brIf(0)), get(3)], 'sum');
  const e = m.make({ m: { js: x => x * 100 } });
  const o = new Mod(), oii = o.type([I32], [I32]);
  o.func([I32], [I32], [], [get(0), i32(-7), O.i32_add], 'far');
  const { far } = o.make();
  for (const by of [e.by, e.tailBy]) {
    eq(often(by, 5, e.inc), 6);
    eq(often(by, 5, e.dbl), 10);
    eq(often(by, 5, far), -2);
    traps(() => by(5, null));
    throws(() => by(5, x => x), TypeError);
    throws(() => by(5, e.one), TypeError, '', 'a function of another type');
    throws(() => by(5), TypeError);
  }
  eq(often(e.one, 7, 1), 8);
  eq(often(e.one, 7, 0), 14);
  eq(often(e.viaJs, 3), 300);
  eq(often(e.known, 3), 8);
  traps(() => e.none(1));
  ok(e.give(1) === e.inc);
  eq(e.give(0), null);
  eq(often(e.sum, 1000, e.inc, far), 1000 * 1001 - 6000);
  throws(() => e.sum(1, null, far), TypeError);
}
{
  const m = new Mod(), many = Array.from({ length: 30 }, (_, i) => [I32, F64, I64][i % 3]), t = m.type(many, [F64, I32, I64]);
  const f = m.func(many, [F64, I32, I64], [], [get(28), get(27), get(29)], 'f');
  m.func([refOrNull(t)], [F64, I32, I64], [], [many.map((x, i) => (x === I32 ? i32(i) : x === F64 ? f64(i) : i64(i))), get(0), callRef(t)], 'go');
  m.func([refOrNull(t)], [F64, I32, I64], [], [many.map((x, i) => (x === I32 ? i32(i) : x === F64 ? f64(i) : i64(i))), get(0), rcallRef(t)], 'goTail');
  const e = m.make();
  eq(String(often(e.go, e.f)), '28,27,29');
  eq(String(often(e.goTail, e.f)), '28,27,29');
}

// what branches on null, with values below it on the stack
{
  const m = new Mod(), v = m.type([], [I32]), two = m.type([], [I32, I32]);
  const f = m.func([], [I32], [], i32(42), 'f');
  m.func([refOrNull(v)], [I32], [], [block(I32, i32(-1), get(0), brOnNull(0), callRef(v), O.i32_add)], 'orNot');
  m.func([refOrNull(v), I32], [I32], [], [block({ type: m.type([], [I32, ref(v)]) }, get(1), get(0), brOnNonNull(0), O.drop, i32(-5), O.return), callRef(v), O.i32_add], 'non');
  m.func([refOrNull(v)], [I32], [], [get(0), refAsNonNull, callRef(v)], 'must');
  m.func([refOrNull(v)], [I32], [], [get(0), refIsNull], 'isNull');
  m.func([ref(v)], [I32], [], [get(0), refIsNull], 'never');
  m.func([ref(v)], [I32], [], [block(undefined, get(0), brOnNull(0), callRef(v), O.return), i32(-1)], 'neverBr');
  // out of the function, and over some levels
  m.func([refOrNull(v), I32], [I32], [], [block(undefined, block(undefined, block(I32, get(1), get(0), brOnNull(3), callRef(v), O.i32_add), O.return)), O.unreachable], 'out');
  // in a loop: the reference is a local that changes
  m.func([I32, refOrNull(v)], [I32], [I32, refOrNull(v)], [get(1), set(3), block(undefined, loop(undefined, get(3), brOnNull(1), callRef(v), get(2), O.i32_add, set(2),
    get(0), i32(1), O.i32_sub, tee(0), O.i32_eqz, iff(undefined, [nullOf(v), set(3)]), br(0))), get(2)], 'count');
  // external references have another null
  m.func([EXTERNREF], [EXTERNREF], [], [block(undefined, get(0), brOnNull(0), O.return), refNull(EXTERNREF)], 'ext');
  m.func([EXTERNREF], [ref(EXTERNREF)], [], [get(0), refAsNonNull], 'extMust');
  m.func([EXTERNREF], [I32], [], [block(ref(EXTERNREF), get(0), brOnNonNull(0), i32(0), O.return), O.drop, i32(1)], 'extNon');
  const e = m.make();
  eq(often(e.orNot, e.f), 41);
  eq(often(e.orNot, null), -1);
  eq(often(e.non, e.f, 3), 45);
  eq(often(e.non, null, 3), -5);
  eq(often(e.must, e.f), 42);
  traps(() => e.must(null));
  eq(e.isNull(null), 1);
  eq(e.isNull(e.f), 0);
  eq(often(e.never, e.f), 0);
  eq(often(e.neverBr, e.f), 42);
  eq(often(e.out, e.f, 8), 50);
  eq(often(e.out, null, 8), 8);
  eq(often(e.count, 100, e.f), 4200);
  eq(often(e.count, 100, null), 0);
  const x = {};
  for (const [y, n] of [[x, 1], [undefined, 1], [0, 1], [null, 0]]) {
    eq(often(e.ext, y), y);
    eq(often(e.extNon, y), n);
  }
  eq(often(e.extMust, x), x);
  traps(() => e.extMust(null));
}

// tables and globals that never hold null
{
  const m = new Mod(), v = m.type([], [I32]), r = ref(v);
  const a = m.func([], [I32], [], i32(1), 'a'), b = m.func([], [I32], [], i32(2), 'b');
  m.tables.push([0x40, 0, r, [1, 3, 9], refFunc(a), 0x0b]);
  m.n[1] = 1;
  m.export('t', 1, 0);
  m.global(r, true, refFunc(b), 'g');
  m.global(refOrNull(v), true, nullOf(v), 'gn');
  m.global(r, false, refFunc(b), 'gc');
  m.elemExprs(r, [refFunc(b)], 0, i32(1));
  m.func([I32], [I32], [], [get(0), tget(0), callRef(v)], 'at');
  m.func([I32], [I32], [], [get(0), callInd(v)], 'ind');
  m.func([I32, r], [], [], [get(0), get(1), tset(0)], 'put');
  m.func([], [I32], [], [refFunc(b), i32(2), tabGrow(0)], 'grow');
  m.func([], [], [], [i32(0), refFunc(b), i32(3), tabFill(0)], 'fill');
  m.func([], [I32], [], [gget(0), callRef(v)], 'viaG');
  const e = m.make();
  eq([0, 1, 2].map(e.at).join(), '1,2,1');
  eq([0, 1, 2].map(e.ind).join(), '1,2,1');
  e.put(2, e.b);
  eq(e.at(2), 2);
  throws(() => e.put(2, null), TypeError);
  throws(() => e.t.set(0, null), TypeError);
  throws(() => e.t.set(0, () => 1), TypeError);
  e.t.set(0, e.b);
  eq(e.at(0), 2);
  eq(e.grow(), 3);
  eq(e.at(4), 2);
  e.t.set(0, e.a);
  e.fill();
  eq(e.at(0), 2);
  eq(e.viaG(), 2);
  e.g.value = e.a;
  eq(e.viaG(), 1);
  throws(() => { e.g.value = null; }, TypeError);
  throws(() => { e.g.value = e.at; }, TypeError);
  e.gn.value = e.a;
  e.gn.value = null;
  ok(e.gc.value === e.b);
}

// functions that take each other; the same group twice is one, and another module has it too
{
  const m = new Mod();
  const t = m.rec([{ params: [refOrNull(0), I32], results: [I32] }]);
  const u = m.rec([{ params: [refOrNull(1), I32], results: [I32] }]);        // the same as number 0
  const f = m.funcOf(t, [], [get(1), O.i32_eqz, iff(I32, i32(0), [get(0), get(1), i32(1), O.i32_sub, get(0), callRef(t), i32(2), O.i32_add])], 'f');
  m.funcOf(u, [], [get(0), get(1), get(0), callRef(t)], 'g');
  const e = m.make();
  eq(often(e.f, e.f, 10), 20);
  eq(often(e.g, e.f, 10), 20);
  const o = new Mod();
  o.type([], []);
  const w = o.rec([{ params: [refOrNull(1), I32], results: [I32] }]);
  o.importTable('m', 't', FUNCREF, 1);
  o.import('m', 'f', FUNC, u32(w));
  o.funcOf(w, [], [get(0), get(1), i32(0), callInd(w)], 'viaTable');
  const table = new WebAssembly.Table({ element: 'anyfunc', initial: 1 });
  table.set(0, e.f);
  eq(often(o.make({ m: { t: table, f: e.f } }).viaTable, e.f, 4), 8);
  // two in a group are other types than the same one alone
  const p = new Mod();
  p.rec([{ params: [refOrNull(0), I32], results: [I32] }, { params: [], results: [] }]);
  p.import('m', 'f', FUNC, u32(0));
  throws(() => p.make({ m: { f: e.f } }), WebAssembly.LinkError);
}

// subtypes: in a call through a table, for imports, and in what the checker lets through
{
  const m = new Mod();
  const base = m.rec([{ params: [], results: [FUNCREF], open: true }]);
  const sub = m.rec([{ params: [], results: [refOrNull(base)], sup: base, open: true }]);
  const last = m.rec([{ params: [], results: [ref(base)], sup: sub }]);
  const other = m.rec([{ params: [], results: [refOrNull(base)], open: true }]);
  const a = m.funcOf(base, [], refNull(FUNCREF), 'a');
  const b = m.funcOf(sub, [], nullOf(base), 'b'), c = m.funcOf(last, [], refFunc(a), 'c'), d = m.funcOf(other, [], nullOf(base), 'd');
  m.table(FUNCREF, 5, undefined, 't');
  m.elem(i32(0), [a, b, c, d]);
  for (const [n, t] of [['base', base], ['sub', sub], ['last', last], ['other', other]]) {
    m.func([I32], [FUNCREF], [], [get(0), callInd(t)], n);
    m.func([I32], [FUNCREF], [], [get(0), [0x13, u32(t), 0]], `${n}Tail`);
  }
  m.func([refOrNull(sub)], [FUNCREF], [], [get(0), callRef(base)], 'up');
  const e = m.make();
  const works = { base: [0, 1, 2], sub: [1, 2], last: [2], other: [3] };
  for (const n in works)
    for (const f of [e[n], e[`${n}Tail`]])
      for (let i = 0; i < 6; i++)
        if (works[n].includes(i)) eq(often(f, i), i === 2 ? e.a : null, `${n} ${i}`);
        else traps(() => f(i));
  eq(often(e.up, e.b), null);
  ok(often(e.up, e.c) === e.a);
  throws(() => e.up(e.a), TypeError);
  for (const [f, t, good] of [[e.a, 0, 1], [e.b, 0, 1], [e.c, 0, 1], [e.c, 1, 1], [e.a, 1, 0], [e.d, 0, 0], [e.b, 2, 0]]) {
    const o = new Mod();
    o.rec([{ params: [], results: [FUNCREF], open: true }]);
    o.rec([{ params: [], results: [refOrNull(0)], sup: 0, open: true }]);
    o.rec([{ params: [], results: [ref(0)], sup: 1 }]);
    o.import('m', 'f', FUNC, u32(t));
    if (good) o.make({ m: { f } });
    else throws(() => o.make({ m: { f } }), WebAssembly.LinkError);
    const g = new Mod();
    g.types = o.types;
    g.importGlobal('m', 'g', refOrNull(t), false);
    if (good) g.make({ m: { g: f } });
    else throws(() => g.make({ m: { g: f } }), WebAssembly.LinkError);
    g.make({ m: { g: null } });
  }
}

// globals and tables between modules: the same type if they change, a subtype if they do not
{
  const m = new Mod(), v = m.type([], []);
  const f = m.func([], [], [], [], 'f');
  m.global(ref(v), false, refFunc(f), 'c');
  m.global(ref(v), true, refFunc(f), 'v');
  m.table(refOrNull(v), 2, undefined, 't');
  const e = m.make();
  const can = (good, how) => {
    const o = new Mod();
    o.type([I32], []);
    o.type([], []);
    how(o);
    if (good) o.make({ m: e });
    else throws(() => o.make({ m: e }), WebAssembly.LinkError);
  };
  can(true, o => o.importGlobal('m', 'c', ref(1), false));
  can(true, o => o.importGlobal('m', 'c', refOrNull(1), false));
  can(true, o => o.importGlobal('m', 'c', FUNCREF, false));
  can(false, o => o.importGlobal('m', 'c', refOrNull(0), false));
  can(false, o => o.importGlobal('m', 'c', EXTERNREF, false));
  can(true, o => o.importGlobal('m', 'v', ref(1), true));
  can(false, o => o.importGlobal('m', 'v', refOrNull(1), true));
  can(false, o => o.importGlobal('m', 'v', FUNCREF, true));
  can(true, o => o.importTable('m', 't', refOrNull(1), 1));
  can(false, o => o.importTable('m', 't', FUNCREF, 1));
  can(false, o => o.importTable('m', 't', ref(1), 1));
}

// what is valid
{
  const make = (params, results, locals, code, more) => {
    const m = new Mod();
    m.type([], [I32]);
    m.type([I32], []);
    more?.(m);
    m.func(params, results, locals, code, 'f');
    return m;
  };
  const good = (...a) => valid(make(...a), true, String(a[3])), bad = (...a) => valid(make(...a), false, String(a[3]));
  good([ref(0)], [refOrNull(0)], [], get(0));
  bad([refOrNull(0)], [ref(0)], [], get(0));
  good([ref(0)], [FUNCREF], [], get(0));
  bad([FUNCREF], [refOrNull(0)], [], get(0));
  bad([ref(0)], [ref(1)], [], get(0));
  bad([ref(0)], [EXTERNREF], [], get(0));
  good([refOrNull(NOFUNC)], [refOrNull(1)], [], get(0));
  good([refOrNull(NOFUNC)], [FUNCREF], [], get(0));
  bad([refOrNull(NOFUNC)], [EXTERNREF], [], get(0));
  good([refOrNull(NOEXTERN)], [EXTERNREF], [], get(0));
  bad([ref(9)], [], [], []);
  bad([], [ref(9)], [], [O.unreachable]);
  good([refOrNull(0)], [ref(0)], [], [get(0), refAsNonNull]);
  bad([I32], [], [], [get(0), refAsNonNull, O.drop]);
  bad([I32], [], [], [get(0), brOnNull(0), O.drop]);
  bad([I32], [], [], [get(0), refIsNull, O.drop]);
  good([refOrNull(0)], [I32], [], [get(0), callRef(0)]);
  bad([refOrNull(1)], [I32], [], [get(0), callRef(0)]);
  bad([], [], [], callRef(0));
  bad([], [], [], rcallRef(0));
  bad([FUNCREF], [I32], [], [get(0), callRef(0)]);
  good([refOrNull(NOFUNC)], [I32], [], [get(0), callRef(0)]);
  bad([refOrNull(0)], [I32], [], [get(0), callRef(7)]);
  bad([refOrNull(0)], [I64], [], [get(0), rcallRef(0)]);
  good([refOrNull(0)], [I32], [], [get(0), rcallRef(0)]);
  // locals that have to be set first
  good([ref(0)], [ref(0)], [ref(0)], [get(0), set(1), get(1)]);
  bad([ref(0)], [ref(0)], [ref(0)], get(1));
  good([ref(0)], [], [ref(0)], []);
  good([ref(0)], [ref(0)], [ref(0)], [get(0), tee(1), O.drop, get(1)]);
  bad([ref(0)], [ref(0)], [ref(0)], [block(undefined, get(0), set(1)), get(1)]);
  good([ref(0)], [ref(0)], [ref(0)], [get(0), set(1), block(undefined, get(1), O.drop), get(1)]);
  good([ref(0)], [], [ref(0)], [block(undefined, get(0), set(1), block(undefined, get(1), O.drop))]);
  bad([ref(0), I32], [], [ref(0)], [get(1), iff(undefined, [get(0), set(2)], [get(2), O.drop])]);
  good([ref(0), I32], [], [ref(0)], [get(1), iff(undefined, [get(0), set(2)], [get(0), set(2), get(2), O.drop])]);
  bad([ref(0), I32], [ref(0)], [ref(0)], [get(1), iff(undefined, [get(0), set(2)], [get(0), set(2)]), get(2)]);
  bad([ref(0)], [], [ref(0)], [loop(undefined, get(0), set(1)), get(1), O.drop]);
  bad([ref(0)], [], [ref(0)], [O.unreachable, get(1), O.drop]);
  good([], [], [refOrNull(0)], [get(0), O.drop]);
  bad([ref(0)], [], [I32, ref(0), ref(0)], [get(0), set(2), get(3), O.drop]);
  // code that is not reached
  good([], [ref(0)], [], [O.unreachable, refAsNonNull]);
  good([], [I32], [], [O.unreachable, callRef(0)]);
  if (!node) bad([], [I32], [], [O.unreachable, refAsNonNull]);      // V8 takes this one and the two like it
  bad([], [], [], [O.unreachable, i32(1), refAsNonNull, O.drop]);
  good([], [], [], [O.unreachable, brOnNull(0), O.drop]);
  if (!node) bad([], [I32], [], [O.unreachable, brOnNull(0), O.i32_add]);
  good([], [], [], [block(ref(0), O.unreachable, brOnNonNull(0)), O.drop]);
  if (!node) bad([], [], [], [block(undefined, O.unreachable, brOnNonNull(0))]);
  // labels change the types of what stays
  bad([ref(0), I32], [ref(0)], [], [block(FUNCREF, get(0), get(1), brIf(0)), O.drop, get(0), get(1), O.drop, O.drop]);
  bad([ref(0), I32], [I32], [], [block(FUNCREF, get(0), get(1), brIf(0), callRef(0), O.return), O.drop, i32(1)]);
  good([ref(0), I32], [I32], [], [block(ref(0), get(0), get(1), brIf(0), callRef(0), O.return), O.drop, i32(1)]);
  good([ref(0), I32], [FUNCREF], [], [block(FUNCREF, get(0), get(1), [0x0e, 1, 0, 1])]);
  good([ref(0), ref(1), I32], [FUNCREF], [], [get(0), get(1), get(2), selectT(FUNCREF)]);
  bad([ref(0), ref(0), I32], [FUNCREF], [], [get(0), get(1), get(2), O.select]);
  bad([ref(0), I32], [ref(0)], [], [get(1), iff(ref(0), get(0), refNull(FUNCREF))]);
  good([ref(0), I32], [refOrNull(0)], [], [get(0), get(1), iff({ type: 2 }, [])], m => m.type([ref(0)], [refOrNull(0)]));
  bad([refOrNull(0), I32], [ref(0)], [], [get(0), get(1), iff({ type: 2 }, [])], m => m.type([refOrNull(0)], [ref(0)]));
  // parts of the module
  bad([], [], [], [], m => m.table(ref(0), 1));
  good([], [], [], [], m => m.table(refOrNull(0), 1));
  bad([], [], [], [], m => m.tables.push([0x40, 0, ref(0), [0, 1], nullOf(0), 0x0b]));
  bad([], [], [], [], m => m.global(ref(0), false, nullOf(0)));
  good([], [], [], [], m => m.global(refOrNull(0), false, nullOf(0)));
  good([], [], [], [], m => m.global(FUNCREF, false, nullOf(0)));
  bad([], [], [], [], m => m.global(refOrNull(0), false, refNull(FUNCREF)));
  good([], [], [], [], m => m.global(refOrNull(0), false, refNull(NOFUNC)));
  bad([], [], [], [], m => { m.table(refOrNull(0), 1); m.elemExprs(refOrNull(1), [nullOf(1)], 0, i32(0)); });
  good([], [], [], [], m => { m.table(FUNCREF, 1); m.elemExprs(refOrNull(1), [nullOf(1)], 0, i32(0)); });
  // groups and subtypes
  const types = (ok_, ...groups) => { const m = new Mod(); groups.forEach(g => m.rec(g)); valid(m, ok_, JSON.stringify(groups)); };
  types(true, [], [{}]);
  types(true, [{ params: [ref(1)] }, { params: [ref(0)] }]);
  types(false, [{ params: [ref(2)] }, { params: [ref(0)] }]);
  types(false, [{ params: [ref(1)] }], [{ params: [ref(0)] }]);
  types(false, [{ sup: 0 }]);
  types(false, [{ sup: 1 }, { open: true }]);
  types(true, [{ open: true }, { sup: 0 }]);
  types(false, [{}, { sup: 0 }]);
  types(false, [{ open: true }, { sup: 0, params: [I32] }]);
  types(true, [{ open: true, params: [ref(0)], results: [FUNCREF] }, { sup: 0, params: [refOrNull(0)], results: [ref(1)] }]);
  types(false, [{ open: true, params: [refOrNull(0)] }, { sup: 0, params: [ref(0)] }]);
  types(false, [{ open: true, results: [ref(0)] }, { sup: 0, results: [FUNCREF] }]);
  types(true, [{ open: true }], [{ open: true }], [{ open: true, results: [ref(0)] }], [{ sup: 2, results: [ref(1)] }]);
}

done('typed');
