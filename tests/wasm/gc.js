// Structs, arrays, small integers as references, and casts. Node says the same to all of it. For engines built with QJS_WASM_GC.
import {
  Mod, O, I32, I64, F32, F64, V128, FUNCREF, EXTERNREF, i32, i64, f32, f64, get, set, tee, gget, gset, tget, tset, block, loop, iff, br, brIf, call, callRef, refNull, refIsNull,
  refFunc, ref, refOrNull, nullOf, refAsNonNull, selectT, ANYREF, EQREF, I31REF, STRUCTREF, ARRAYREF, NONE, I8, I16, mut, structNew, structDefault, structGet, structGetS,
  structGetU, structSet, arrayNew, arrayDefault, arrayFixed, arrayData, arrayElem, arrayGet, arrayGetS, arrayGetU, arraySet, arrayLen, arrayFill, arrayCopy, arrayInitData,
  arrayInitElem, refTest, refTestNull, refCast, refCastNull, brOnCast, brOnCastFail, toAny, toExtern, refI31, i31GetS, i31GetU, refEq,
} from './asm.js';
import { eq, ok, throws, done } from './lib.js';

const often = (f, ...a) => { let r; for (let i = 0; i < 12; i++) r = f(...a); return r; };
const traps = (f, text) => { for (let i = 0; i < 12; i++) throws(f, WebAssembly.RuntimeError, text); };

// fields of all kinds, one after the other
{
  const m = new Mod();
  const s = m.rec([{ fields: [mut(I8), mut(I16), mut(I32), mut(I64), mut(F32), mut(F64), mut(I8), mut(EXTERNREF), mut(FUNCREF), mut(ANYREF), mut(I16)] }]);
  const r = ref(s), kinds = [I32, I32, I32, I64, F32, F64, I32, EXTERNREF, FUNCREF, ANYREF, I32];
  m.func(kinds, [r], [], [kinds.map((_, i) => get(i)), structNew(s)], 'make');
  m.func([], [r], [], structDefault(s), 'zero');
  kinds.forEach((t, i) => {
    const packed = [0, 1, 6, 10].includes(i);
    m.func([r], [t], [], [get(0), (packed ? structGetS : structGet)(s, i)], `get${i}`);
    if (packed) m.func([r], [t], [], [get(0), structGetU(s, i)], `getu${i}`);
    m.func([refOrNull(s), t], [], [], [get(0), get(1), structSet(s, i)], `set${i}`);
  });
  const e = m.make(), x = { x: 1 };
  const o = often(e.make, -1, 70000, -5, -7n, 1.5, 2.25, 200, x, e.zero, x, 0x8001);
  const all = p => kinds.map((_, i) => e[`get${i}`](p));
  const show = a => a.map(v => (typeof v === 'bigint' ? `${v}n` : typeof v === 'object' && v !== null ? 'obj' : typeof v === 'function' ? 'fn' : String(v))).join();
  eq(show(all(o)), '-1,4464,-5,-7n,1.5,2.25,-56,obj,fn,obj,-32767');
  eq([0, 1, 6, 10].map(i => e[`getu${i}`](o)).join(), '255,4464,200,32769');
  ok(e.get7(o) === x && e.get9(o) === x && e.get8(o) === e.zero);
  const z = e.zero();
  eq(show(all(z)), '0,0,0,0n,0,0,0,null,null,null,0');
  e.set3(z, 1n << 40n);
  e.set0(z, 0x17f);
  e.set9(z, 5);
  e.set7(z, 'text');
  e.set5(z, -0);
  eq(show(all(z)), '127,0,0,1099511627776n,0,0,0,text,null,5,0');
  ok(Object.is(e.get5(z), -0));
  traps(() => e.set2(null, 1), 'null');
  throws(() => e.get2({}), TypeError);
  throws(() => e.get2(null), TypeError);
  throws(() => e.get2(x), TypeError);
  // what JavaScript sees
  eq(typeof o, 'object');
  eq(Object.getPrototypeOf(o), null);
  eq(Object.isExtensible(o), false);
  eq(Reflect.ownKeys(o).length, 0);
  eq(o.y, undefined);
  throws(() => { 'use strict'; o.y = 1; }, TypeError);
  const map = new WeakMap([[o, 7]]);
  e.set9(z, o);
  ok(e.get9(z) === o);
  eq(map.get(e.get9(z)), 7);
}

// one object that so many elements hold that its count comes to the limits of a count of 16 bits, and that lives when they let go of it
{
  const m = new Mod();
  const s = m.rec([{ fields: [mut(I32)] }]), a = m.rec([{ array: mut(refOrNull(s)) }]);
  m.func([I32], [ref(s)], [], [get(0), structNew(s)], 'make');
  m.func([I32], [ref(a)], [], [get(0), arrayDefault(a)], 'array');
  // elements from 0 to n - 1, one after the other: (a, v, n)
  m.func([ref(a), refOrNull(s), I32], [], [I32], [block(undefined, loop(undefined, get(3), get(2), O.i32_ge_u, brIf(1),
    get(0), get(3), get(1), arraySet(a), get(3), i32(1), O.i32_add, set(3), br(0)))], 'put');
  m.func([ref(s)], [I32], [], [get(0), structGet(s, 0)], 'get');
  const e = m.make(), many = e.array(200000);
  for (const n of [1, 5, 16384, 32766, 32767, 32768, 32769, 49152, 65536, 70000, 200000]) {
    const o = e.make(n), other = e.make(-n);
    e.put(many, o, n);
    e.put(many, o, n);
    eq(e.get(o), n);
    e.put(many, other, n);
    for (let i = 0; i < 100; i++) e.make(7);
    eq(e.get(o), n);
    eq(e.get(other), -n);
    e.put(many, null, n);
    for (let i = 0; i < 100; i++) e.make(7);
    eq(e.get(other), -n);
  }
}

// lists and trees: many objects, garbage among them, and what is reached stays
{
  const m = new Mod();
  const n = m.rec([{ fields: [I32, mut(refOrNull(0))] }]), L = refOrNull(n);
  m.func([I32], [L], [L], [loop(undefined, get(0), get(1), structNew(n), set(1), get(0), i32(1), O.i32_sub, tee(0), brIf(0)), get(1)], 'list');
  m.func([L], [I64], [I64], [block(undefined, loop(undefined, get(0), refIsNull, brIf(1), get(1), get(0), structGet(n, 0), O.i64_extend_i32_s, O.i64_add, set(1), get(0), structGet(n, 1), set(0), br(0))),
    get(1)], 'sum');
  // turn it around
  m.func([L], [L], [L, L], [block(undefined, loop(undefined, get(0), refIsNull, brIf(1), get(0), structGet(n, 1), set(2), get(0), get(1), structSet(n, 1), get(0), set(1), get(2), set(0), br(0))), get(1)], 'turn');
  // short lists, thrown away at once, beside one that stays
  m.func([I32, I32], [I64], [L, I64], [get(1), call(0), set(2),
    loop(undefined, get(3), i32(50), call(0), call(1), O.i64_add, set(3), get(0), i32(1), O.i32_sub, tee(0), brIf(0)), get(3), get(2), call(1), O.i64_add], 'churn');
  // rings that nobody has: only the collector of cycles finds them
  m.func([I32], [I32], [L, L, I32], [loop(undefined, i32(3), nullOf(n), structNew(n), tee(1), i32(4), get(1), structNew(n), tee(2), structSet(n, 1),
    get(3), get(2), structGet(n, 1), structGet(n, 0), O.i32_add, set(3), get(0), i32(1), O.i32_sub, tee(0), brIf(0)), get(3)], 'rings');
  const e = m.make();
  eq(often(e.sum, e.list(1000)), 500500n);
  const l = e.list(300000);
  eq(e.sum(l), 45000150000n);
  eq(e.sum(e.turn(l)), 45000150000n);
  eq(e.sum(l), 1n);
  eq(e.churn(20000, 1000), 20000n * 1275n + 500500n);
  eq(e.rings(100000), 300000);
}

// arrays: every kind of element
for (const [t, get1, a, b] of [[I8, arrayGetS, -3, 100], [I16, arrayGetS, -300, 1000], [I32, arrayGet, -70000, 1], [I64, arrayGet, -7n, 1n << 50n],
  [F32, arrayGet, 1.5, -2.5], [F64, arrayGet, 0.1, 1e300], [EXTERNREF, arrayGet, 'a', {}], [ANYREF, arrayGet, 17, [1]]]) {
  const m = new Mod(), A = m.rec([{ array: mut(t) }]), r = refOrNull(A), v = t === I8 || t === I16 ? I32 : t;
  m.func([v, I32], [r], [], [get(0), get(1), arrayNew(A)], 'make');
  m.func([I32], [r], [], [get(0), arrayDefault(A)], 'zero');
  m.func([v, v], [r], [], [get(0), get(1), get(0), arrayFixed(A, 3)], 'three');
  m.func([r, I32], [v], [], [get(0), get(1), get1(A)], 'get');
  m.func([r, I32, v], [], [], [get(0), get(1), get(2), arraySet(A)], 'set');
  m.func([ARRAYREF], [I32], [], [get(0), arrayLen], 'len');
  m.func([r, I32, v, I32], [], [], [get(0), get(1), get(2), get(3), arrayFill(A)], 'fill');
  m.func([r, I32, r, I32, I32], [], [], [get(0), get(1), get(2), get(3), get(4), arrayCopy(A, A)], 'copy');
  const e = m.make(), list = p => Array.from({ length: e.len(p) }, (_, i) => e.get(p, i));
  const same = (p, want) => { const l = list(p); eq(l.length, want.length); l.forEach((x, i) => ok(Object.is(x, want[i]) || (t === F32 && Math.abs(x - want[i]) < 1e-6), `${i}`)); };
  const zero = t === I64 ? 0n : t === EXTERNREF || t === ANYREF ? null : 0;
  same(often(e.make, a, 4), [a, a, a, a]);
  same(e.make(a, 0), []);
  same(e.zero(3), [zero, zero, zero]);
  const p = often(e.three, a, b);
  same(p, [a, b, a]);
  e.set(p, 0, b);
  same(p, [b, b, a]);
  const q = e.make(a, 8);
  e.fill(q, 2, b, 3);
  same(q, [a, a, b, b, b, a, a, a]);
  e.copy(q, 0, q, 1, 4);
  same(q, [a, b, b, b, b, a, a, a]);
  e.copy(q, 4, q, 3, 4);
  same(q, [a, b, b, b, b, b, a, a]);
  e.copy(q, 5, p, 0, 3);
  same(q, [a, b, b, b, b, b, b, a]);
  e.fill(q, 8, a, 0);
  e.copy(q, 8, p, 3, 0);
  for (const f of [() => e.get(p, 3), () => e.get(p, -1), () => e.set(p, 3, a), () => e.fill(p, 2, a, 2), () => e.fill(p, 4, a, 0), () => e.copy(p, 1, q, 0, 3), () => e.copy(q, 0, p, 1, 3),
    () => e.fill(p, 1, a, -1)]) traps(f, 'array element access out of bounds');
  for (const f of [() => e.get(null, 0), () => e.len(null), () => e.set(null, 0, a), () => e.fill(null, 0, a, 0), () => e.copy(null, 0, p, 0, 0), () => e.copy(p, 0, null, 0, 0)]) traps(f, 'null');
  traps(() => e.zero(-1), 'too large');
}

// from segments
{
  const m = new Mod(), B = m.rec([{ array: mut(I16) }]), F = m.rec([{ array: mut(FUNCREF) }]), C = m.rec([{ array: I64 }]);
  const f = m.func([], [I32], [], i32(3), 'f');
  m.data(undefined, [1, 2, 3, 4, 5, 6, 7, 8, 9]);
  m.elemPassive([f, f]);
  {
    m.func([I32, I32], [ref(B)], [], [get(0), get(1), arrayData(B, 0)], 'b');
    m.func([I32, I32], [ref(C)], [], [get(0), get(1), arrayData(C, 0)], 'c');
    m.func([I32, I32], [ref(F)], [], [get(0), get(1), arrayElem(F, 0)], 'e');
    m.func([ref(B), I32, I32, I32], [], [], [get(0), get(1), get(2), get(3), arrayInitData(B, 0)], 'ib');
    m.func([ref(F), I32, I32, I32], [], [], [get(0), get(1), get(2), get(3), arrayInitElem(F, 0)], 'ie');
    m.func([ref(B), I32], [I32], [], [get(0), get(1), arrayGetU(B)], 'gb');
    m.func([ref(C), I32], [I64], [], [get(0), get(1), arrayGet(C)], 'gc');
    m.func([ref(F), I32], [FUNCREF], [], [get(0), get(1), arrayGet(F)], 'ge');
    const e = m.make(), b = often(e.b, 1, 4);
    eq([0, 1, 2, 3].map(i => e.gb(b, i)).join(), '770,1284,1798,2312');
    eq(e.gc(e.c(1, 1), 0), 0x0908070605040302n);
    e.ib(b, 1, 0, 2);
    eq([0, 1, 2, 3].map(i => e.gb(b, i)).join(), '770,513,1027,2312');
    ok(e.ge(e.e(0, 2), 1) === e.f);
    e.ie(e.e(0, 2), 0, 1, 1);
    traps(() => e.b(2, 4));
    traps(() => e.c(2, 1));
    traps(() => e.e(1, 2));
    traps(() => e.ib(b, 3, 0, 2));
    traps(() => e.ie(e.e(0, 1), 0, 2, 1));
  }
}

// casts: subtypes, null, small integers, objects of JavaScript
{
  const m = new Mod();
  const A = m.rec([{ fields: [I32], open: true }]), B = m.rec([{ fields: [I32, I32], sup: A, open: true }]), C = m.rec([{ fields: [I32, I32, F64], sup: B }]);
  const D = m.rec([{ fields: [I32, I32], sup: A }]), R = m.rec([{ array: I32 }]);
  m.func([I32], [ANYREF], [], [
    block(undefined, block(undefined, block(undefined, block(undefined, block(undefined, block(undefined, block(undefined, get(0), [0x0e, 7, 0, 1, 2, 3, 4, 5, 6, 6]),
      i32(1), structNew(A), O.return), i32(1), i32(2), structNew(B), O.return), i32(1), i32(2), f64(3), structNew(C), O.return), i32(1), i32(4), structNew(D), O.return),
    i32(9), i32(2), arrayNew(R), O.return), get(0), refI31, O.return), nullOf(NONE)], 'make');
  const to = { any: ANYREF, eq: EQREF, i31: I31REF, struct: STRUCTREF, array: ARRAYREF, none: NONE, A, B, C, D, R };
  for (const [n, t] of Object.entries(to)) {
    m.func([ANYREF], [I32], [], [get(0), refTest(t)], `test_${n}`);
    m.func([ANYREF], [I32], [], [get(0), refTestNull(t)], `testn_${n}`);
    m.func([ANYREF], [ANYREF], [], [get(0), refCast(t)], `cast_${n}`);
    m.func([ANYREF], [ANYREF], [], [get(0), refCastNull(t)], `castn_${n}`);
    m.func([ANYREF], [I32], [], [i32(10), block(ref(t), get(0), brOnCast(0, refOrNull(ANYREF), ref(t)), O.drop, i32(11), O.return), O.drop, i32(2), O.i32_add], `br_${n}`);
    m.func([ANYREF], [I32], [], [i32(20), block(ANYREF, get(0), brOnCastFail(0, refOrNull(ANYREF), refOrNull(t)), O.drop, i32(21), O.return), O.drop, i32(2), O.i32_add], `fail_${n}`);
  }
  const e = m.make();
  const is = { 0: 'any eq struct A', 1: 'any eq struct A B', 2: 'any eq struct A B C', 3: 'any eq struct A D', 4: 'any eq array R', 5: 'any eq i31', js: 'any', str: 'any', big: 'any', num: 'any', int: 'any eq i31' };
  const js = { js: {}, str: 'text', big: 1n << 70n, num: 1.5, int: 77 };
  for (const [k, what] of Object.entries(is)) {
    const v = k in js ? js[k] : e.make(+k);
    for (const n in to) {
      const yes = what.split(' ').includes(n);
      eq(often(e[`test_${n}`], v), +yes, `${k} ${n}`);
      eq(e[`testn_${n}`](v), +yes);
      eq(often(e[`br_${n}`], v), yes ? 12 : 11);
      eq(often(e[`fail_${n}`], v), yes ? 21 : 22);
      if (yes) {
        ok(Object.is(e[`cast_${n}`](v), v) && Object.is(e[`castn_${n}`](v), v));
      } else {
        traps(() => e[`cast_${n}`](v), 'cast');
        traps(() => e[`castn_${n}`](v), 'cast');
      }
    }
  }
  for (const n in to) {
    eq(e[`test_${n}`](null), 0);
    eq(e[`testn_${n}`](null), 1);
    eq(e[`br_${n}`](null), 11);
    eq(e[`fail_${n}`](null), 21);
    traps(() => e[`cast_${n}`](null), 'cast');
    eq(e[`castn_${n}`](null), null);
  }
}

// what is converted in code that is not reached can stand for a reference that is not null
ok(new WebAssembly.Module(new Uint8Array([0,0x61,0x73,0x6d,1,0,0,0, 1,11,2,0x60,0,1,0x64,0x6f,0x60,0,1,0x64,0x6e, 3,4,3,0,1,1, 10,21,3, 5,0,0,0xfb,0x1b,0x0b, 5,0,0,0xfb,0x1a,0x0b, 7,0,0,0xfb,0x1b,0xfb,0x1a,0x0b])));

// small integers, equality, and the way to external references and back
{
  const m = new Mod(), S = m.rec([{ fields: [] }]);
  m.func([I32], [ref(I31REF)], [], [get(0), refI31], 'i31');
  m.func([refOrNull(I31REF)], [I32], [], [get(0), i31GetS], 's');
  m.func([refOrNull(I31REF)], [I32], [], [get(0), i31GetU], 'u');
  m.func([I32], [I32], [], [get(0), refI31, i31GetS, get(0), refI31, i31GetU, O.i32_xor], 'both');
  m.func([EQREF, EQREF], [I32], [], [get(0), get(1), refEq], 'eq');
  m.func([], [ref(S)], [], structDefault(S), 'obj');
  m.func([EXTERNREF], [EXTERNREF], [], [get(0), toAny, toExtern], 'round');
  m.func([ANYREF], [ANYREF], [], [get(0), toExtern, toAny], 'round2');
  m.func([EXTERNREF], [I32], [], [get(0), toAny, refTest(EQREF)], 'isEq');
  m.func([I32], [EXTERNREF], [], [get(0), refI31, toExtern], 'num');
  const e = m.make();
  for (const [x, s, u] of [[0, 0, 0], [5, 5, 5], [-1, -1, 0x7fffffff], [0x3fffffff, 0x3fffffff, 0x3fffffff], [0x40000000, -0x40000000, 0x40000000], [0x7fffffff, -1, 0x7fffffff], [-0x80000000, 0, 0]]) {
    eq(often(e.i31, x), s);
    eq(e.s(s), s);
    eq(e.u(s), u);
    eq(often(e.both, x), s ^ u);
    eq(e.num(x), s);
  }
  for (const x of [0x40000000, -0x40000001, 1.5, -0, NaN, 'a', {}, undefined, true, 1n]) throws(() => e.s(x), TypeError);
  traps(() => e.s(null), 'null');
  eq(e.s(-0x40000000), -0x40000000);
  const a = e.obj(), b = e.obj();
  eq(often(e.eq, a, a), 1);
  eq(often(e.eq, a, b), 0);
  eq(e.eq(null, null), 1);
  eq(e.eq(null, a), 0);
  eq(e.eq(5, 5), 1);
  eq(e.eq(5, 6), 0);
  ok(a !== b);
  for (const x of [null, undefined, 0, -0, 1.5, NaN, 0x40000000, -5, 2 ** 40, 'x', Symbol.iterator, 1n, 1n << 80n, true, {}, () => 1, a, e.obj]) {
    ok(Object.is(often(e.round, x), x), String(typeof x));
    ok(Object.is(often(e.round2, x), x), String(typeof x));
  }
  eq(e.isEq(a), 1);
  eq(e.isEq({}), 0);
  eq(e.isEq(7), 1);
  eq(e.isEq(null), 0);
}

// constant expressions, globals, tables, and elements that are made once
{
  const m = new Mod(), S = m.rec([{ fields: [mut(I32), refOrNull(0)] }]), A = m.rec([{ array: mut(I32) }]), V = m.rec([{ array: refOrNull(S) }]);
  const g = m.global(ref(S), false, [i32(1), i32(2), nullOf(S), structNew(S), structNew(S)], 'g');
  m.global(ref(A), false, [i32(1), i32(2), i32(3), arrayFixed(A, 3)], 'a');
  m.global(ref(A), false, [i32(7), i32(2), arrayNew(A)], 'n');
  m.global(ref(A), false, [i32(2), arrayDefault(A)], 'd');
  m.global(ref(V), false, [structDefault(S), gget(g), arrayFixed(V, 2)], 'v');
  m.global(ANYREF, true, [i32(-3), refI31], 'i');
  m.global(ref(A), false, [Array.from({ length: 200 }, (_, i) => i32(i)), arrayFixed(A, 200)], 'long');
  m.table(refOrNull(S), 4, undefined, 't');
  m.elemExprs(refOrNull(S), [gget(g), [i32(5), nullOf(S), structNew(S)], nullOf(S), [i32(6), gget(g), structNew(S)]], 0, i32(0));
  m.func([refOrNull(S)], [I32], [], [get(0), structGet(S, 0)], 'x');
  m.func([refOrNull(S)], [refOrNull(S)], [], [get(0), structGet(S, 1)], 'next');
  m.func([ref(A), I32], [I32], [], [get(0), get(1), arrayGet(A)], 'at');
  m.func([ref(V), I32], [refOrNull(S)], [], [get(0), get(1), arrayGet(V)], 'vat');
  const e = m.make();
  eq(e.x(e.g.value), 1);
  eq(e.x(e.next(e.g.value)), 2);
  eq([0, 1, 2].map(i => e.at(e.a.value, i)).join(), '1,2,3');
  eq([0, 1].map(i => e.at(e.n.value, i)).join(), '7,7');
  eq(e.at(e.d.value, 1), 0);
  eq(e.at(e.long.value, 199), 199);
  ok(e.vat(e.v.value, 1) === e.g.value && e.vat(e.v.value, 0) !== e.g.value);
  eq(e.i.value, -3);
  e.i.value = e.g;
  ok(e.i.value === e.g);
  ok(e.t.get(0) === e.g.value);
  eq(e.x(e.t.get(1)), 5);
  ok(e.t.get(1) === e.t.get(1));
  eq(e.t.get(2), null);
  ok(e.next(e.t.get(3)) === e.g.value);
  e.t.set(2, e.t.get(1));
  ok(e.t.get(2) === e.t.get(1));
  throws(() => e.t.set(2, {}), TypeError);
  throws(() => e.t.set(2, e.a.value), TypeError);
  // the same types in another module
  const o = new Mod(), S2 = o.rec([{ fields: [mut(I32), refOrNull(0)] }]);
  o.importGlobal('m', 'g', ref(S2), false);
  o.func([], [I32], [], [gget(0), structGet(S2, 1), structGet(S2, 0)], 'two');
  eq(o.make({ m: { g: e.g } }).two(), 2);
  const p = new Mod(), S3 = p.rec([{ fields: [I32, refOrNull(0)] }]);
  p.importGlobal('m', 'g', ref(S3), false);
  throws(() => p.make({ m: { g: e.g } }), WebAssembly.LinkError);
}

// cycles over JavaScript and wasm, in the middle of a call
{
  const m = new Mod(), S = m.rec([{ fields: [mut(ANYREF), mut(EXTERNREF), mut(refOrNull(0)), I32] }]), r = refOrNull(S);
  const js = m.importFunc('m', 'js', [ANYREF], [ANYREF]);
  m.func([ANYREF], [ref(S)], [], [get(0), nullOf(EXTERNREF), nullOf(S), i32(7), structNew(S)], 'make');
  m.func([r, ANYREF], [], [], [get(0), get(1), structSet(S, 0)], 'put');
  m.func([r], [ANYREF], [], [get(0), structGet(S, 0)], 'any');
  // only the stack has the inner one, which is in a ring with the outer one, while JavaScript runs the collector
  m.func([], [I32], [r, r], [nullOf(NONE), nullOf(EXTERNREF), nullOf(S), i32(1), structNew(S), tee(0),
    nullOf(NONE), nullOf(EXTERNREF), get(0), i32(41), structNew(S), structSet(S, 2), get(0), structGet(S, 2), set(1), nullOf(S), set(0),
    nullOf(NONE), call(js), O.drop, get(1), structGet(S, 3), get(1), structGet(S, 2), structGet(S, 3), O.i32_add], 'ring');
  const collect = globalThis.std?.gc ?? globalThis.gc ?? (() => {});
  const e = m.make({ m: { js: x => { collect(); return x; } } });
  for (let i = 0; i < 200; i++) {
    const o = { big: new Array(100).fill(i) }, s = e.make(o);
    o.s = s;
    ok(e.any(s) === o);
  }
  collect();
  eq(often(e.ring), 42);
  const s = e.make(e.make);
  e.put(s, s);
  ok(e.any(s) === s);
}

// a ring that nobody has holds an object without references, which only the stack has when the collector takes the ring
{
  const m = new Mod(), S = m.rec([{ fields: [mut(ANYREF), mut(refOrNull(0))] }]), N = m.rec([{ fields: [mut(I32)] }]), A = m.rec([{ array: mut(refOrNull(N)) }]), s = refOrNull(S);
  const js = m.importFunc('m', 'js', [], []);
  const G = m.global(s, true, nullOf(S)), churn = m.func([I32], [], [], [loop(undefined, i32(-1), structNew(N), O.drop, get(0), i32(1), O.i32_sub, tee(0), brIf(0))], 'churn');
  const mk = m.func([I32], [], [s], [get(0), structNew(N), nullOf(S), structNew(S), tee(1), get(1), structSet(S, 1), get(1), gset(G)], 'mk');
  const take = m.func([], [ANYREF], [], [gget(G), structGet(S, 0), nullOf(S), gset(G)], 'take');
  // writes over what earlier calls left on the stack
  const deep = m.func([I32], [I32], [], [get(0), O.i32_eqz, iff(I32, i32(0), [get(0), i32(1), O.i32_sub, call(m.funcs.length + 1), get(0), O.i32_add])], 'deep');
  // so many objects that the stack is searched; and as many that stay, which take the memory that was given up
  const fill = m.func([I32], [refOrNull(A)], [refOrNull(A)], [get(0), arrayDefault(A), set(1),
    loop(undefined, get(1), get(0), i32(1), O.i32_sub, tee(0), i32(-1), structNew(N), arraySet(A), get(0), brIf(0)), get(1)], 'fill');
  const clean = [i32(500), call(deep), O.drop], many = [clean, i32(40000), call(churn)];
  m.func([I32], [I32], [ANYREF], [get(0), call(mk), many, call(take), set(1), many, clean, call(js), i32(40000), call(fill), O.drop, get(1), refCast(N), structGet(N, 0)], 'leaf');
  const e = m.make({ m: { js: () => { (globalThis.std?.gc ?? globalThis.gc ?? (() => {}))(); } } });
  for (let i = 0; i < 20; i++)
    eq(e.leaf(i), i);
}

// what is valid
{
  const make = (params, results, locals, code, more) => {
    const m = new Mod();
    m.rec([{ fields: [mut(I32), I8, ref(ANYREF)], open: true }]);           // 0
    m.rec([{ fields: [mut(I32), I8, ref(0), mut(I64)], sup: 0 }]);          // 1
    m.rec([{ array: mut(I16) }]);                                           // 2
    m.rec([{ array: ref(0) }]);                                             // 3
    m.rec([{ array: mut(refOrNull(0)) }]);                                  // 4
    m.rec([{ params: [], results: [] }]);                                   // 5
    more?.(m);
    m.func(params, results, locals, code, 'f');
    return m;
  };
  const good = (...a) => eq(WebAssembly.validate(make(...a).bytes()), true, String(a[3])), bad = (...a) => eq(WebAssembly.validate(make(...a).bytes()), false, String(a[3]));
  // which is part of which
  const all = { any: ANYREF, eq: EQREF, i31: I31REF, struct: STRUCTREF, array: ARRAYREF, none: NONE, 0: 0, 1: 1, 2: 2 };
  const up = { any: 'any', eq: 'any eq', i31: 'any eq i31', struct: 'any eq struct', array: 'any eq array', none: 'any eq i31 struct array none 0 1 2', 0: 'any eq struct 0', 1: 'any eq struct 0 1', 2: 'any eq array 2' };
  for (const a in all)
    for (const b in all) (up[a].split(' ').includes(b) ? good : bad)([refOrNull(all[a])], [refOrNull(all[b])], [], get(0));
  for (const t of [FUNCREF, EXTERNREF, I32]) {
    bad([t], [ANYREF], [], get(0));
    bad([ANYREF], [t], [], get(0));
  }
  bad([refOrNull(NONE)], [FUNCREF], [], get(0));
  bad([refOrNull(NONE)], [EXTERNREF], [], get(0));
  // structs
  good([ref(0)], [I32], [], [get(0), structGet(0, 0)]);
  good([ref(1)], [I32], [], [get(0), structGet(0, 0)]);
  bad([ref(0)], [I32], [], [get(0), structGet(1, 0)]);
  bad([ref(0)], [I32], [], [get(0), structGet(0, 1)]);
  good([ref(0)], [I32], [], [get(0), structGetU(0, 1)]);
  bad([ref(0)], [I32], [], [get(0), structGetS(0, 0)]);
  bad([ref(0)], [I32], [], [get(0), structGet(0, 3)]);
  bad([ref(0)], [I32], [], [get(0), structGet(2, 0)]);
  bad([ref(0)], [I32], [], [get(0), structGet(5, 0)]);
  bad([ref(0)], [I32], [], [get(0), structGet(99, 0)]);
  bad([ANYREF], [I32], [], [get(0), structGet(0, 0)]);
  good([ref(0)], [], [], [get(0), i32(1), structSet(0, 0)]);
  bad([ref(0)], [], [], [get(0), i32(1), structSet(0, 1)]);
  bad([ref(0)], [], [], [get(0), i64(1), structSet(0, 0)]);
  bad([], [ref(0)], [], structDefault(0));
  good([ref(ANYREF)], [ref(0)], [], [i32(1), i32(2), get(0), structNew(0)]);
  bad([ANYREF], [ref(0)], [], [i32(1), i32(2), get(0), structNew(0)]);
  bad([ref(ANYREF)], [ref(1)], [], [i32(1), i32(2), get(0), structNew(0)]);
  bad([], [ref(0)], [], [i32(1), i32(2), structNew(0)]);
  bad([], [], [], [structNew(5), O.drop]);
  // arrays
  good([ref(2)], [I32], [], [get(0), i32(0), arrayGetS(2)]);
  bad([ref(2)], [I32], [], [get(0), i32(0), arrayGet(2)]);
  bad([ref(4)], [refOrNull(0)], [], [get(0), i32(0), arrayGetU(4)]);
  bad([ref(3), ref(0)], [], [], [get(0), i32(0), get(1), arraySet(3)]);
  good([ref(4), ref(1)], [], [], [get(0), i32(0), get(1), arraySet(4)]);
  bad([ref(4)], [], [], [get(0), i32(0), nullOf(ARRAYREF), arraySet(4)]);
  bad([], [ref(3)], [], [i32(1), arrayDefault(3)]);
  good([ref(0)], [ref(3)], [], [get(0), i32(1), arrayNew(3)]);
  good([ref(0)], [ref(3)], [], [get(0), get(0), arrayFixed(3, 2)]);
  bad([ref(0)], [ref(3)], [], [get(0), arrayFixed(3, 2)]);
  bad([ref(0)], [I32], [], [get(0), arrayLen]);
  good([ref(4), ref(3)], [], [], [get(0), i32(0), get(1), i32(0), i32(0), arrayCopy(4, 3)]);
  bad([ref(4), ref(3)], [], [], [get(1), i32(0), get(0), i32(0), i32(0), arrayCopy(3, 4)]);
  bad([ref(4), ref(2)], [], [], [get(0), i32(0), get(1), i32(0), i32(0), arrayCopy(4, 2)]);
  bad([ref(3), ref(0)], [], [], [get(0), i32(0), get(1), i32(0), arrayFill(3)]);
  const data = m => m.data(undefined, [1, 2]), elem = m => m.elemExprs(refOrNull(0), [nullOf(0)]);
  good([], [ref(2)], [], [i32(0), i32(0), arrayData(2, 0)], data);
  bad([], [ref(2)], [], [i32(0), i32(0), arrayData(2, 1)], data);
  bad([], [ref(4)], [], [i32(0), i32(0), arrayData(4, 0)], data);
  good([], [ref(4)], [], [i32(0), i32(0), arrayElem(4, 0)], elem);
  bad([], [ref(3)], [], [i32(0), i32(0), arrayElem(3, 0)], elem);
  bad([], [ref(2)], [], [i32(0), i32(0), arrayElem(2, 0)], elem);
  // casts
  good([EQREF], [ref(0)], [], [get(0), refCast(0)]);
  bad([FUNCREF], [ref(0)], [], [get(0), refCast(0)]);
  bad([EXTERNREF], [I32], [], [get(0), refTest(0)]);
  good([FUNCREF], [I32], [], [get(0), refTest(5)]);
  bad([EQREF], [ref(0)], [], [get(0), refCastNull(0)]);
  good([ANYREF], [ref(0)], [], [get(0), brOnCast(0, refOrNull(ANYREF), ref(0)), O.unreachable]);
  bad([ANYREF], [ref(0)], [], [get(0), brOnCast(0, refOrNull(ANYREF), refOrNull(0)), O.unreachable]);
  bad([ANYREF], [ref(0)], [], [get(0), brOnCast(0, refOrNull(EQREF), ref(0)), O.unreachable]);
  bad([EQREF], [ref(0)], [], [get(0), brOnCast(0, refOrNull(STRUCTREF), ref(ANYREF)), O.unreachable]);
  good([ANYREF], [ref(ANYREF)], [], [get(0), brOnCastFail(0, refOrNull(ANYREF), refOrNull(0)), O.unreachable]);
  good([ANYREF], [ANYREF], [], [get(0), brOnCastFail(0, refOrNull(ANYREF), ref(0))]);
  bad([ANYREF], [ref(ANYREF)], [], [get(0), brOnCastFail(0, refOrNull(ANYREF), ref(0))]);
  bad([ANYREF], [], [], [get(0), brOnCast(0, refOrNull(ANYREF), ref(0)), O.drop]);
  // the others
  bad([ANYREF, EQREF], [I32], [], [get(0), get(1), refEq]);
  bad([FUNCREF, FUNCREF], [I32], [], [get(0), get(1), refEq]);
  bad([EQREF], [I32], [], [get(0), i31GetS]);
  bad([I64], [ref(I31REF)], [], [get(0), refI31]);
  good([ref(EXTERNREF)], [ref(ANYREF)], [], [get(0), toAny]);
  bad([EXTERNREF], [ref(ANYREF)], [], [get(0), toAny]);
  bad([ANYREF], [ANYREF], [], [get(0), toAny]);
  bad([], [], [], [[0xfb, 31]]);
  bad([], [], [], [callRef(0)]);
  // types and constant expressions
  const types = (yes, ...groups) => { const m = new Mod(); groups.forEach(g => m.rec(g)); eq(WebAssembly.validate(m.bytes()), yes, JSON.stringify(groups)); };
  types(false, [{ fields: [I32], open: true }, { fields: [], sup: 0 }]);
  types(false, [{ fields: [mut(I32)], open: true }, { fields: [I32], sup: 0 }]);
  types(false, [{ fields: [mut(ANYREF)], open: true }, { fields: [mut(EQREF)], sup: 0 }]);
  types(true, [{ fields: [ANYREF], open: true }, { fields: [EQREF], sup: 0 }]);
  types(false, [{ fields: [I8], open: true }, { fields: [I16], sup: 0 }]);
  types(false, [{ fields: [I32], open: true }, { array: I32, sup: 0 }]);
  types(false, [{ open: true }, { fields: [], sup: 0 }]);
  types(true, [{ fields: [ref(1)] }, { array: ref(2) }, { params: [ref(0)] }]);
  const deep = n => Array.from({ length: n }, (_, i) => [{ fields: [], open: true, sup: i ? i - 1 : undefined }]);
  types(true, ...deep(64));
  types(false, ...deep(65));
  const constant = (yes, type, code, more) => (yes ? good : bad)([], [], [], [], m => { more?.(m); m.global(type, false, code); });
  constant(true, ref(2), [i32(1), i32(2), arrayFixed(2, 2)]);
  constant(false, ref(2), [i32(1), arrayFixed(2, 2)]);
  constant(false, ref(2), [i64(1), arrayFixed(2, 1)]);
  constant(false, ref(2), [i32(0), i32(0), arrayData(2, 0)], data);
  constant(false, ref(0), structDefault(0));
  constant(false, I32, [i32(1), refI31, i31GetS]);
  constant(true, EXTERNREF, [i32(1), refI31, toExtern]);
  constant(true, ANYREF, [i32(1), refI31, toExtern, toAny]);
}

// what JavaScript cannot do with an object, it is told; and tables it makes for them
{
  const m = new Mod(), t = m.rec([{ fields: [I32] }]);
  m.func([], [ref(t)], [], structDefault(t), 'make');
  const o = new WebAssembly.Instance(new WebAssembly.Module(m.bytes())).exports.make();
  eq(o.x, undefined);
  for (const f of [() => { o.x = 1; }, () => { o[0] = 1; }, () => delete o.x, () => delete o[0], () => { Object.create(o).x = 1; }, () => Object.defineProperty(o, 'x', { value: 1 })])
    throws(f, TypeError);
  for (const f of ['preventExtensions', 'seal', 'freeze']) throws(() => Object[f](o), TypeError);
  eq(Reflect.preventExtensions(o), false);
  eq(Object.isExtensible(o), false);
  // the same without strict mode
  throws(new Function('o', 'o.x = 1').bind(null, o), TypeError);
  throws(new Function('o', 'delete o.x').bind(null, o), TypeError);
  for (const element of ['anyref', 'eqref', 'structref']) {
    const table = new WebAssembly.Table({ element, initial: 1 });
    eq(table.get(0), null);
    table.set(0, o);
    eq(table.get(0), o);
  }
  throws(() => new WebAssembly.Table({ element: 'arrayref', initial: 1 }, o), TypeError);
  const n = new Mod();
  n.table(ref(0x6e), 1, 9, 't');
  n.rec([{ fields: [] }]);
  n.tables[0] = [0x40, 0, n.tables[0], i32(1), refI31, 0x0b];
  const table = new WebAssembly.Instance(new WebAssembly.Module(n.bytes())).exports.t;
  eq(table.get(0), 1);
  throws(() => table.grow(1), TypeError);
  throws(() => table.set(0), TypeError);
  eq(table.grow(1, 7), 1);
  eq(table.get(1), 7);
}

done('gc');
