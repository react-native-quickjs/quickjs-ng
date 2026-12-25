// Random programs over structs, arrays and casts: gc-fuzz.js FIRST COUNT. Prints what each returns, or how it traps, which is the same in every engine and
// for every way to run a function. For engines built with QJS_WASM_GC. `gc-fuzz.js FIRST COUNT bytes` changes bytes of the modules instead, prints nothing and
// needs only not to crash.
import {
  Mod, O, I32, I64, F32, F64, EXTERNREF, i32, i64, f32, f64, get, set, tee, gget, gset, tget, tset, block, loop, iff, br, brIf, call, refIsNull, ref, refOrNull, nullOf,
  selectT, ANYREF, EQREF, I31REF, STRUCTREF, ARRAYREF, NONE, I8, I16, mut, structNew, structDefault, structGet, structGetS, structGetU, structSet, arrayNew, arrayDefault,
  arrayFixed, arrayGet, arrayGetS, arrayGetU, arraySet, arrayLen, arrayFill, arrayCopy, refTest, refTestNull, refCast, refCastNull, brOnCast, brOnCastFail, toAny, toExtern, refI31,
  i31GetS, i31GetU, refEq, brOnNull,
} from './asm.js';
import { random } from './lib.js';

const args = globalThis.scriptArgs !== undefined ? scriptArgs.slice(1) : process.argv.slice(2);
const first = +(args[0] ?? 1), count = +(args[1] ?? 100), damage = args[2] === 'bytes', collect = globalThis.std?.gc ?? globalThis.gc ?? (() => {});

for (let seed = first; seed < first + count; seed++) {
  const rnd = random(seed), n = k => rnd() % k, pick = a => a[n(a.length)];
  const m = new Mod();
  // the types: a chain of structs, two of its own, and arrays; all in one group, so each may name each
  const NS = 5, NA = 3, structs = [], arrays = [];
  const num = () => pick([I32, I32, I64, F64, F32, I8, I16]);
  const refType = () => pick([refOrNull(n(NS)), refOrNull(NS + n(NA)), refOrNull(ANYREF), refOrNull(EQREF), refOrNull(EXTERNREF)]);
  const field = () => mut(n(2) ? num() : refType());
  for (let i = 0; i < NS; i++) {
    const sup = i === 1 || i === 2 ? i - 1 : i === 3 ? 0 : undefined;
    structs.push({ fields: [...(sup === undefined ? [] : structs[sup].fields), ...Array.from({ length: 1 + n(3) }, field)], sup, open: true });
  }
  arrays.push({ array: field() }, { array: mut(num()) }, { array: mut(refType()) });
  m.rec([...structs, ...arrays]);
  const js = m.importFunc('m', 'js', [refOrNull(ANYREF)], [refOrNull(ANYREF)]);

  const plain = t => (t === I8 || t === I16 ? I32 : t), same = (a, b) => String(a) === String(b);
  const kind = t => (Array.isArray(t) ? (t[1] < NS ? 'S' : t[1] < NS + NA ? 'A' : t[1]) : t);
  const G = refOrNull(ANYREF), T = refOrNull(0);
  const g = m.global(G, true, nullOf(NONE)), tab = m.table(T, 4);
  const funcs = [];
  let locals, params, left;
  const numbers = { [I32]: () => i32(pick([0, 1, 2, 3, -1, 7, 100, 0x40000000, rnd() | 0])), [I64]: () => i64(BigInt(pick([0, 1, -1, rnd() | 0]))), [F32]: () => f32(pick([0, 1.5, -2])), [F64]: () => f64(pick([0, 0.5, 1e10, -3])) };
  const local = t => { const a = locals.map((x, i) => i).filter(i => same(locals[i], t)); return a.length ? pick(a) : -1; };
  const index = d => (n(60) ? i32(n(4)) : expr(I32, d));
  // a field of type t somewhere: [struct, number] or [array]
  const where = t => {
    const all = [];
    structs.forEach((s, i) => s.fields.forEach((f, k) => { if (same(plain(f.mut), t)) all.push([i, k, f.mut]); }));
    arrays.forEach((a, i) => { if (same(plain(a.array.mut), t)) all.push([NS + i, -1, a.array.mut]); });
    return all.length ? pick(all) : null;
  };
  const read = ([i, k, f], d) => {
    const packed = f === I8 || f === I16, s = n(2);
    return k < 0 ? [sure(i, d), index(d), (packed ? (s ? arrayGetS : arrayGetU) : arrayGet)(i)] : [sure(i, d), (packed ? (s ? structGetS : structGetU) : structGet)(i, k)];
  };
  const make = (i, d) => {
    if (i < NS) return n(3) ? [structs[i].fields.map(f => expr(plain(f.mut), d)), structNew(i)] : structDefault(i);
    const t = plain(arrays[i - NS].array.mut);
    switch (n(3)) {
      case 0: return [i32(n(20) ? 4 + n(3) : n(4)), arrayDefault(i)];
      case 1: return [expr(t, d), i32(n(20) ? 4 + n(3) : n(4)), arrayNew(i)];
      default: { const k = n(20) ? 4 : n(4); return [Array.from({ length: k }, () => expr(t, d)), arrayFixed(i, k)]; }
    }
  };
  // one that is hardly ever null
  const sure = (i, d, always) => (always || n(40) ? block(ref(i), block(undefined, expr(refOrNull(i), d), brOnNull(0), br(1)), make(i, 0)) : expr(refOrNull(i), d));
  const anyCode = d => expr(pick([refOrNull(n(NS + NA)), refOrNull(EQREF), G]), d);
  function expr(t, d = 3) {
    const l = local(t);
    if (d <= 0 || left <= 0 || n(4) === 0) {
      if (l >= 0 && n(4)) return get(l);
      return Array.isArray(t) ? (t[1] < NS + NA && d > -2 && n(8) ? make(t[1], Math.min(d, 0) - 1) : t[1] === EXTERNREF ? nullOf(EXTERNREF) : nullOf(NONE)) : numbers[t]();
    }
    left--;
    d--;
    const w = where(t);
    if (w && n(3) === 0) return read(w, d);
    const f = funcs.filter(x => same(x.result, t));
    if (f.length && n(6) === 0) { const x = pick(f); return [x.params.map(p => expr(p, d)), call(x.at)]; }
    if (n(10) === 0) return [expr(I32, d), iff(t, expr(t, d), expr(t, d))];
    if (n(12) === 0) return [expr(t, d), expr(t, d), expr(I32, d), selectT(t)];
    switch (kind(t)) {
      case I32:
        switch (n(8)) {
          case 0: return [anyCode(d), refTest(pick([n(NS + NA), I31REF, STRUCTREF, ARRAYREF, EQREF, NONE]))];
          case 1: return [anyCode(d), refTestNull(n(NS + NA))];
          case 2: return [expr(refOrNull(EQREF), d), expr(refOrNull(EQREF), d), refEq];
          case 3: return [anyCode(d), refIsNull];
          case 4: return [sure(NS + n(NA), d), arrayLen];
          case 5: return [n(30) ? [expr(I32, d), refI31] : [anyCode(d), refCast(I31REF)], pick([i31GetS, i31GetU])];
          default: return [expr(I32, d), expr(I32, d), pick([O.i32_add, O.i32_sub, O.i32_xor, O.i32_and])];
        }
      case I64: return n(2) ? [expr(I32, d), O.i64_extend_i32_s] : [expr(I64, d), expr(I64, d), pick([O.i64_add, O.i64_xor])];
      case F32: return [expr(F32, d), expr(F32, d), O.f32_add];
      case F64: return n(2) ? [expr(I32, d), O.f64_convert_i32_s] : [expr(F64, d), expr(F64, d), O.f64_add];
      case 'S': case 'A': {
        const i = t[1];
        if (n(60) === 0) return [anyCode(d), refCastNull(i)];
        if (n(4) === 0) return [block(ref(i), anyCode(d), brOnCast(0, G, ref(i)), O.drop, make(i, d))];
        if (n(6) === 0) return [block(G, anyCode(d), brOnCastFail(0, G, refOrNull(i)), O.drop, make(i, d), refCastNull(ANYREF)), n(30) ? [refTestNull(i), iff(refOrNull(i), make(i, 0), nullOf(NONE))] : refCastNull(i)];
        if (i === 0 && n(4) === 0) return [i32(n(5)), tget(tab)];
        if ((i === 0 || i === 1) && n(3) === 0) return expr(refOrNull(i + 1), d);
        return make(i, d);
      }
      case EXTERNREF: return [expr(G, d), toExtern];
      case ANYREF:
        switch (n(5)) {
          case 0: return gget(g);
          case 1: return [expr(refOrNull(EXTERNREF), d), toAny];
          case 2: return [expr(G, d), call(js)];
          default: break;
        }
      // fall through
      default: return n(3) ? expr(refOrNull(n(NS + NA)), d) : [expr(I32, d), refI31];
    }
  }
  function stmt(depth) {
    left--;
    const i = n(NS), k = n(structs[i].fields.length), a = n(NA), at = plain(arrays[a].array.mut), l = n(locals.length);
    switch (n(depth > 0 ? 10 : 8)) {
      case 0: case 1: return l < params || l >= 2 + params ? [expr(locals[l]), set(l)] : [];
      case 2: return [sure(i, 3), expr(plain(structs[i].fields[k].mut)), structSet(i, k)];
      case 3: return [sure(NS + a, 3), index(1), expr(at), arraySet(NS + a)];
      case 4: return [sure(NS + a, 3), index(1), expr(at), i32(n(30) ? n(2) : 4), arrayFill(NS + a)];
      case 5: return [sure(NS + a, 3), i32(n(3)), sure(NS + a, 3, true) /* engines differ in what they say when this is null and the target too short */, i32(n(3)), i32(n(3)), arrayCopy(NS + a, NS + a)];
      case 6: return [expr(G), gset(g)];
      case 7: return [i32(n(4)), expr(T), tset(tab)];
      case 8: return [expr(I32), iff(undefined, stmts(depth - 1), stmts(depth - 1))];
      default: {
        const c = params + depth - 1;               // its counter
        return [i32(1 + n(12)), set(c), loop(undefined, stmts(depth - 1), get(c), i32(1), O.i32_sub, tee(c), brIf(0))];
      }
    }
  }
  function stmts(depth) { return Array.from({ length: 1 + n(4) }, () => (left > 0 ? stmt(depth) : [])); }

  // a number that depends on what a reference leads to
  const h = m.n[0], P = [G, I32];
  const mix = t => (t === I64 ? [O.i32_wrap_i64] : t === F64 ? [O.i64_reinterpret_f64, O.i32_wrap_i64] : t === F32 ? O.i32_reinterpret_f32 : []);
  const one = (t, code) => [get(2), i32(31), O.i32_mul, code, Array.isArray(t) ? [t[1] === EXTERNREF ? toAny : [], get(1), i32(1), O.i32_sub, call(h)] : mix(t), O.i32_add, set(2)];
  const got = (f, i) => (f === I8 || f === I16 ? structGetS(i[0], i[1]) : structGet(i[0], i[1]));
  m.func(P, [I32], [I32, ...Array.from({ length: NS + NA }, (_, i) => refOrNull(i)), I32], [
    get(1), O.i32_eqz, iff(undefined, [i32(1), O.return]), get(0), refIsNull, iff(undefined, [i32(2), O.return]),
    get(0), refTest(I31REF), iff(undefined, [get(0), refCast(I31REF), i31GetS, O.return]),
    [2, 1, 3, 0, 4].map(i => [get(0), refTest(i), iff(undefined, [get(0), refCast(i), set(3 + i), i32(10 + i), set(2),
      structs[i].fields.map((f, k) => one(plain(f.mut), [get(3 + i), got(f.mut, [i, k])])), get(2), O.return])]),
    arrays.map((a, k) => { const i = NS + k, t = a.array.mut; return [get(0), refTest(i), iff(undefined, [get(0), refCast(i), set(3 + i), get(3 + i), arrayLen, set(2),
      block(undefined, loop(undefined, get(3 + NS + NA), get(3 + i), arrayLen, O.i32_ge_u, brIf(1),
        one(plain(t), [get(3 + i), get(3 + NS + NA), (t === I8 || t === I16 ? arrayGetS : arrayGet)(i)]), get(3 + NS + NA), i32(1), O.i32_add, set(3 + NS + NA), br(0))),
      get(2), O.return])]; }),
    i32(3)], 'hash');
  const numParams = [I32, I64, F64];
  for (let k = 0; k < 4; k++) {
    const p = Array.from({ length: n(4) }, () => (n(3) ? refType() : pick(numParams))), result = n(4) ? refType() : I32;
    params = p.length;
    locals = [...p, I32, I32, I32, I64, F64, refOrNull(0), refOrNull(n(NS)), refOrNull(NS), refOrNull(NS + n(NA)), G, refOrNull(EQREF), refOrNull(EXTERNREF)];
    left = 60;
    const at = m.func(p, [result], locals.slice(params), [stmts(2), expr(result, 4)]);
    funcs.push({ at, params: p, result });
  }
  // called from outside with what comes from outside
  const last = funcs.map((f, i) => {
    left = 0;
    locals = [G, I32];
    params = 2;
    m.func([G, I32], [I32], [], [f.params.map(p => (same(p, G) ? get(0) : same(p, I32) ? get(1) : expr(p, 0))), call(f.at),
      f.result === I32 ? [] : [kind(f.result) === EXTERNREF ? toAny : [], i32(4), call(h)]], `r${i}`);
    return `r${i}`;
  });
  m.func([], [G], [], gget(g), 'g');
  if (damage) {
    const good = m.bytes();
    for (let k = 0; k < 40; k++) {
      const b = new Uint8Array(good);
      for (let c = 1 + n(3); c > 0; c--) b[8 + n(b.length - 8)] = n(3) ? b[8 + n(b.length - 8)] : n(256);
      try {
        new WebAssembly.Module(b);          // running it may take for ever
      } catch { /* most are invalid */ }
    }
    continue;
  }
  const out = [];
  let calls = 0;
  try {
    const e = m.make({ m: { js: x => { if (++calls % 64 === 0) collect(); return calls % 5 ? x : calls; } } });
    for (let i = 0; i < 12; i++) {
      const f = last[i % 4], x = [null, 5, 'text', {}, 1.5][i % 5];
      try { out.push(e[f](i > 6 ? e.g() : x, i)); } catch (err) {
        if (!(err instanceof WebAssembly.RuntimeError) && !(err instanceof RangeError)) throw err;
        out.push(/null/.test(err.message) ? 'null' : /cast/.test(err.message) ? 'cast' : /array/.test(err.message) ? 'array' : /table/.test(err.message) ? 'table' : err.message);
      }
    }
    out.push(e.hash(e.g(), 5), calls);
  } catch (err) { out.push(`no module: ${err.message}`); }
  console.log(`${seed}: ${out.join(' ')}`);
}
