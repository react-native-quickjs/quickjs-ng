// Random functions that throw and catch, in both forms: exn-fuzz.js FIRST COUNT. Prints what each call gave, which is the same in every engine
// and for every way to run a function. With `bytes` as a third argument the modules are damaged instead, and no more than an error may happen.
import {
  Mod, O, I32, I64, F64, V128, EXTERNREF, EXNREF, i32, i64, f64, get, set, tee, gget, gset, block, loop, iff, br, brIf, brTable, call, callInd, refNull, refIsNull, V,
  FUNCREF, throwTag, throwRef, catchTag, catchTagRef, catchAll, catchAllRef, tryTable, tryOld, tryDelegate, rethrow,
} from './asm.js';
import { random } from './lib.js';

const args = globalThis.scriptArgs !== undefined ? scriptArgs.slice(1) : process.argv.slice(2);
const first = +(args[0] ?? 1), count = +(args[1] ?? 100);
const NUM = [I32, I64, F64];
const TAGS = [[], [I32], [I64, F64], [F64, I32, I64, I32, F64, F64, F64, F64, F64, F64, F64, I32, I32, I32, I32, I32, I32], [EXTERNREF, I32]];

function make(seed) {
  const rnd = random(seed * 7919 + 13), n = k => rnd() % k, pick = a => a[n(a.length)];
  const old = n(2) === 0, simd = n(4) === 0, m = new Mod();
  const js = m.importFunc('m', 'js', [I32], [I32]);
  const tags = TAGS.map((t, i) => m.tag(t, `t${i}`));
  m.global(I32, true, i32(200), 'fuel');
  m.global(I64, true, i64(0), 'sum');
  const funcs = [];
  const nf = 2 + n(4);
  m.table(FUNCREF, nf + 1);
  for (let fi = 0; fi < nf; fi++) {
    const params = Array.from({ length: n(5) }, () => pick(NUM)), result = pick(NUM);
    const locals = [I32, I64, F64, EXTERNREF, I32, I32, I32, I32, I32, I32], P = params.length;
    if (!old) locals.push(EXNREF);
    if (simd) locals.push(V128);
    const all = [...params, ...locals], EXN = P + 10, VEC = all.length - 1;
    const same = t => all.map((x, i) => (x === t && !(i >= P + 4 && i < P + 10) ? i : -1)).filter(i => i >= 0);
    let labels = [], loops = 0, size = 0;
    const inside = (l, f) => { labels.unshift(l); const r = f(); labels.shift(); return r; };
    const type = ts => (ts.length === 0 ? undefined : ts.length === 1 ? ts[0] : { type: m.type([], ts) });
    const constant = t => (t === I32 ? i32(pick([0, 1, -1, 7, rnd() | 0])) : t === I64 ? i64(pick([0, 3, -9, rnd()])) : t === F64 ? f64(pick([0, 1.5, -2.25, n(1000)])) : t === V128 ? [i32(n(99)), V(17)] : refNull(t));
    const values = (ts, d) => ts.map(t => expr(t, d - 1));
    const drop = ts => ts.slice().reverse().map(t => {
      const l = t === EXNREF ? [EXN] : t === V128 ? [VEC] : same(t);
      return l.length && n(4) ? set(pick(l)) : O.drop;
    });
    const raise = d => {
      const catches = labels.map((l, i) => (l.caught ? i : -1)).filter(i => i >= 0);
      if (old && catches.length && n(3) === 0) return rethrow(pick(catches));
      if (!old && n(4) === 0) return [get(EXN), refIsNull, iff(undefined, [], [get(EXN), throwRef])];
      const t = n(TAGS.length);
      return [values(TAGS[t], d), throwTag(tags[t])];
    };
    // a block that catches and leaves `ts`
    const catching = (ts, d) => {
      const list = Array.from({ length: n(4) }, () => n(TAGS.length)), any = n(2) === 0;
      if (old) {
        if (n(5) === 0) {
          const code = inside({ ts }, () => [stmts(d - 1), values(ts, d)]);
          return tryDelegate(type(ts), code, n(labels.length));
        }
        const code = inside({ ts }, () => [stmts(d - 1), values(ts, d)]);
        const hs = list.map(t => [tags[t], inside({ ts, caught: true }, () => [drop(TAGS[t]), stmts(d - 1), values(ts, d)])]);
        if (any) hs.push([undefined, inside({ ts, caught: true }, () => [stmts(d - 1), values(ts, d)])]);
        return tryOld(type(ts), code, ...hs);
      }
      const cs = list.map(t => ({ t, ref: n(3) === 0 }));
      if (any) cs.push({ t: -1, ref: n(2) === 0 });
      const got = cs.map(c => [...(c.t < 0 ? [] : TAGS[c.t]), ...(c.ref ? [EXNREF] : [])]);
      const clauses = cs.map((c, i) => {
        let l = i;
        // now and then a label further out that takes the same
        const far = labels.map((x, k) => (String(x.ts) === String(got[i]) ? k : -1)).filter(k => k >= 0);
        if (far.length && n(3) === 0) l = cs.length + 1 + pick(far);
        return c.t < 0 ? (c.ref ? catchAllRef(l) : catchAll(l)) : c.ref ? catchTagRef(tags[c.t], l) : catchTag(tags[c.t], l);
      });
      const saved = labels;
      labels = [{ ts }, ...got.map(g => ({ ts: g })), { ts }, ...labels];
      let code = [tryTable(type(ts), clauses, stmts(d - 1), values(ts, d)), br(cs.length)];
      labels = saved;
      cs.forEach((c, i) => {
        code = [block(type(got[i]), code)];
        labels = [...got.slice(i + 1).map(g => ({ ts: g })), { ts }, ...saved];
        code.push(drop(got[i]), stmts(d - 1), values(ts, d), br(cs.length - 1 - i));
        labels = saved;
      });
      return block(type(ts), code);
    };
    const stmts = d => Array.from({ length: d <= 0 || size > 1500 ? n(2) : 1 + n(3) }, () => stmt(d));
    const stmt = d => {
      size++;
      switch (d <= 0 ? n(3) : n(14)) {
        case 0: case 1: { const t = pick(NUM); return [expr(t, d - 1), set(pick(same(t)) ?? P)]; }
        case 2: return [gget(1), expr(I64, d - 1), O.i64_add, gset(1)];
        case 3: return [expr(I32, d - 1), iff(undefined, inside({ ts: [] }, () => raise(d)))];
        case 4: case 5: return catching([], d);
        case 6: return block(undefined, inside({ ts: [] }, () => stmts(d - 1)));
        case 7: {
          if (loops >= 6) return [];
          const c = P + 4 + loops++;
          // it counts at its start, so that a jump there from anywhere is a turn as well
          const code = inside({ ts: [] }, () => inside({ ts: [] }, () => stmts(d - 1)));
          return [i32(0), set(c), block(undefined, loop(undefined, get(c), i32(1), O.i32_add, tee(c), i32(2 + n(4)), O.i32_gt_s, brIf(1), code, br(0)))];
        }
        case 8: { const l = n(labels.length), t = labels[l].ts; return [values(t, d), expr(I32, d - 1), brIf(l), drop(t)]; }
        case 9: return [expr(I32, d - 1), iff(undefined, inside({ ts: [] }, () => stmts(d - 1)), inside({ ts: [] }, () => stmts(d - 1)))];
        case 10: case 11: { const t = pick(NUM); return [expr(t, d), O.drop]; }
        case 12: {
          const l = labels.map((x, i) => [x.ts, i]).filter(x => x[0].length === 0).map(x => x[1]);
          return l.length > 1 ? block(undefined, inside({ ts: [] }, () => expr(I32, d - 1)), i32(7), O.i32_and, brTable([0, pick(l) + 1, 0, pick(l) + 1, 0], 0)) : [];
        }
        default: return simd ? [get(VEC), get(VEC), V(174), set(VEC)] : [];
      }
    };
    const expr = (t, d) => {
      size++;
      const l = t === EXNREF ? [EXN] : t === V128 ? [VEC] : same(t);
      if (d <= 0 || size > 1500 || (t !== I32 && t !== I64 && t !== F64)) return n(3) && l.length ? get(pick(l)) : constant(t);
      switch (n(9)) {
        case 0: return l.length ? get(pick(l)) : constant(t);
        case 1: return constant(t);
        case 2: case 3: {
          const o = pick(t === I32 ? [O.i32_add, O.i32_sub, O.i32_mul, O.i32_xor, O.i32_rem_u] : t === I64 ? [O.i64_add, O.i64_sub, O.i64_mul, O.i64_xor] : [O.f64_add, O.f64_sub, O.f64_mul]);
          return [expr(t, d - 1), expr(t, d - 1), o];
        }
        case 4: {
          const f = pick([...funcs, undefined, undefined].slice(-4));
          if (f === undefined) return t === I32 ? [expr(I32, d - 1), call(js)] : constant(t);
          const r = f.result, c = n(3) ? call(f.i) : [i32(f.i - 1), callInd(f.type)];
          const conv = r === t ? [] : r === I32 ? (t === I64 ? O.i64_extend_i32_s : O.f64_convert_i32_s) : r === I64 ? (t === I32 ? O.i32_wrap_i64 : O.f64_convert_i64_s) : t === I32 ? O.i32_trunc_sat_f64_s : O.i64_trunc_sat_f64_s;
          return [values(f.params, d), c, conv];
        }
        case 5: case 6: return catching([t], d);
        case 7: return block(t, inside({ ts: [t] }, () => [stmts(d - 1), expr(t, d - 1)]));
        default: return [expr(I32, d - 1), iff(t, inside({ ts: [t] }, () => expr(t, d - 1)), inside({ ts: [t] }, () => [stmts(d - 1), expr(t, d - 1)]))];
      }
    };
    labels = [{ ts: [result] }];
    const code = [gget(0), i32(1), O.i32_sub, gset(0), gget(0), O.i32_eqz, iff(undefined, O.unreachable),
      stmts(5), expr(result, 4)];
    const i = m.func(params, [result], locals, code, `f${fi}`);
    funcs.push({ i, params, result, type: m.type(params, [result]) });
  }
  m.elem(i32(0), funcs.map(f => f.i));
  return { m, funcs, rnd };
}

const words = v => (typeof v === 'bigint' ? `${v}n` : Object.is(v, -0) ? '-0' : String(v));
for (let seed = first; seed < first + count; seed++) {
  const { m, funcs, rnd } = make(seed), out = [];
  let e, depth = 0;
  if (args[2] === 'bytes') {
    const whole = m.bytes();
    for (let k = 0; k < 40; k++) {
      const b = whole.slice();
      for (let j = 1 + (rnd() % 3); j > 0; j--) b[8 + (rnd() % (b.length - 8))] = rnd() & 255;
      try { new WebAssembly.Module(b); } catch (x) { if (!(x instanceof WebAssembly.CompileError)) throw x; }
    }
    continue;
  }
  const js = v => {
    switch (v & 7) {
      case 0: throw `text ${v}`;
      case 1: throw new WebAssembly.Exception(e.t1, [v]);
      case 2: throw new WebAssembly.Exception(e.t4, [`o${v}`, v]);
      case 3: if (depth < 3) { depth++; try { return Number(e.f0(...funcs[0].params.map(t => (t === I64 ? 4n : 4)))) | 0; } finally { depth--; } }
    }
    return v >> 1;
  };
  const what = x => {
    if (x instanceof WebAssembly.Exception) {
      const t = TAGS.findIndex((_, i) => x.is(e[`t${i}`]));
      return `tag ${t}(${TAGS[t].map((_, i) => words(x.getArg(e[`t${t}`], i)))})`;
    }
    return x instanceof WebAssembly.RuntimeError ? 'trap' : x instanceof RangeError ? 'stack' : words(x);
  };
  try {
    e = m.make({ m: { js } });
  } catch (x) {
    console.log(`${seed}: no module: ${globalThis.scriptArgs !== undefined || args.length > 2 ? x : 'refused'}`);
    continue;
  }
  for (let round = 0; round < 3; round++)
    funcs.forEach((f, i) => {
      const a = f.params.map(t => (t === I64 ? BigInt(rnd() % 20) : rnd() % 20));
      let r;
      e.fuel.value = 200;
      depth = 0;
      try { r = words(e[`f${i}`](...a)); } catch (x) { r = `threw ${what(x)}`; }
      out.push(`${r}/${e.fuel.value}/${e.sum.value}`);
    });
  console.log(`${seed}: ${out.join(' ')}`);
}
