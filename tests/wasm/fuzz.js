// Random modules. Run it with the same arguments in two engines, the lines have to be equal:
//
//   qjs tests/wasm/fuzz.js 1 1000        node tests/wasm/fuzz.js 1 1000
//
// The numbers are the first seed and how many modules. Every module is valid and ends; each line has what its functions gave and
// a digest of its memory's size and its integer globals. With `bytes` as a third argument the modules are damaged instead, and all that counts is that nothing worse than an error happens.
import { Mod, O, I32, I64, F32, F64, V128, FUNCREF, V, v128, vload, vstore, rcall, rcallInd, i32, i64, f32, f64, get, set, tee, gget, gset, block, loop, iff, brIf, br, brTable, call, callInd, memGrow,
  memSize, memFill, memCopy, flat } from './asm.js';
import { random } from './lib.js';

const args = typeof scriptArgs !== 'undefined' ? scriptArgs.slice(1) : process.argv.slice(2);
const from = Number(args[0] ?? 1), count = Number(args[1] ?? 200), damage = args[2] === 'bytes';
const T = [I32, I64, F32, F64], ALL = 'add sub mul'.split(' ');
// Vectors by the numbers of the operations; the ones that make numbers with a fraction can make a NaN, whose bits are not the same everywhere.
const range = (a, b, not = []) => Array.from({ length: b - a + 1 }, (_, i) => a + i).filter(x => !not.includes(x));
const V1 = [77, 96, 97, 98, 124, 125, 126, 127, ...range(135, 138), 128, 129, ...range(167, 170), 160, 161, ...range(199, 202), 192, 193, 248, 249, 252, 253];
const V2 = [14, ...range(35, 81, [77]), 101, 102, 110, 111, 112, 113, 114, 115, ...range(118, 121), 123, 130, 133, 134, ...range(142, 153, [148]), 155, ...range(156, 159), 174, 177, ...range(181, 186), ...range(188, 191), 206, 209, ...range(213, 223)];
const V1F = [103, 104, 105, 106, 224, 225, 227, 94, 250, 251], V2F = range(228, 235), V1D = [116, 117, 122, 148, 236, 237, 239, 95, 254, 255], V2D = range(240, 247);
const VS = [107, 108, 109, 139, 140, 141, 171, 172, 173, 203, 204, 205], VI = [83, 99, 100, 131, 132, 163, 164, 195, 196];
const name = t => ({ [I32]: 'i32', [I64]: 'i64', [F32]: 'f32', [F64]: 'f64' })[t];
const FUEL = 0;                         // the global that counts turns of loops and calls

function build(seed) {
  const rnd = random(seed * 2654435761), pick = l => l[rnd() % l.length], m = new Mod();
  const tame = rnd() % 4 !== 0, vectors = rnd() % 2 === 0;          // tame: few traps, so more of the program runs
  m.memory(1, 3, 'mem');
  m.global(I32, true, i32(3000), 'fuel');
  const globals = T.map(t => m.global(t, true, constant(t), `g${name(t)}`));
  const funcs = [];
  function constant(t) {
    const edge = [0, 1, -1, 2, 7, 31, 32, 63, 64, 127, 128, 255, 256, 65535, 65536, 0x7fffffff, -0x80000000];
    if (t === V128) return v128(Array.from({ length: 16 }, () => (rnd() % 3 ? rnd() & 255 : pick([0, 255, 128, 127, 1]))));
    if (t === I32) return i32(rnd() % 3 ? pick(edge) : rnd());
    if (t === I64) return i64(rnd() % 3 ? pick([...edge, 0x7fffffffffffffffn, -0x8000000000000000n, 0x100000000n]) : (BigInt(rnd()) << 32n) | BigInt(rnd()));
    const v = rnd() % 3 ? pick([0, -0, 1, -1, 0.5, 1.5, 1e10, -1e10, 1e30, 3.25, Infinity, -Infinity, 2147483648, 4294967296]) : (rnd() - 2 ** 31) / 1024;
    return t === F32 ? f32(v) : f64(v);
  }
  // Stop when the fuel is used up.
  const burn = [gget(FUEL), i32(1), O.i32_sub, gset(FUEL), gget(FUEL), O.i32_eqz, iff(undefined, O.unreachable)];
  const nf = 1 + (rnd() % 4);
  for (let k = 0; k < nf; k++) {
    const params = Array.from({ length: rnd() % 10 }, () => pick(vectors && rnd() % 6 === 0 ? [V128] : T)), locals = [...Array.from({ length: 1 + (rnd() % 12) }, () => pick(T)), ...(vectors ? [V128, V128, V128, V128] : [])], all = [...params, ...locals];
    const result = pick(T), of = t => all.map((x, i) => (x === t ? i : -1)).filter(i => i >= 0);
    let room = 60 + (rnd() % 200);
    const addr = d => (rnd() % (tame ? 60 : 3) ? [expr(I32, d + 1), i32(0xfff), O.i32_and] : expr(I32, d + 1));
    // a vector without NaNs: their lanes become 0. What it is made with is in a local that nothing else reads
    const clean = (code, eq) => [code, tee(all.length + 2), get(all.length + 2), get(all.length + 2), V(eq), V(78)];
    const lanes = t => ({ [I32]: () => [27, rnd() % 4], [I64]: () => [29, rnd() % 2], [F32]: () => [31, rnd() % 4], [F64]: () => [33, rnd() % 2] })[t]();
    function vector(d) {
      const e = () => expr(V128, d + 1);
      switch (rnd() % 14) {
        case 0: return [addr(d), vload(pick([0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 92, 93]), pick([0, 3, 16, 65500]))];
        case 1: { const k = rnd() % 4; return [addr(d), e(), vload(84 + k, rnd() % 32, rnd() % (16 >> k))]; }
        case 2: { const t = pick(T), c = [expr(t, d + 1), V(t === I32 ? pick([15, 16, 17]) : t === I64 ? 18 : t === F32 ? 19 : 20)]; return t === F32 ? clean(c, 65) : t === F64 ? clean(c, 71) : c; }
        case 3: { const t = pick([I32, I64]); return [e(), expr(t, d + 1), t === I64 ? V(30, rnd() % 2) : rnd() % 3 ? V(28, rnd() % 4) : rnd() % 2 ? V(23, rnd() % 16) : V(26, rnd() % 8)]; }
        case 4: return [e(), e(), V(13, Array.from({ length: 16 }, () => rnd() % 32))];
        case 5: return [e(), rnd() % 2 ? i32(rnd() % 70) : expr(I32, d + 1), V(pick(VS))];
        case 6: return [e(), e(), e(), V(82)];
        case 7: return clean(rnd() % 3 ? [e(), e(), V(pick(V2F))] : [e(), V(pick(V1F))], 65);
        case 8: return clean(rnd() % 3 ? [e(), e(), V(pick(V2D))] : [e(), V(pick(V1D))], 71);
        case 9: case 10: return [e(), V(pick(V1))];
        default: return [e(), e(), V(pick(V2))];
      }
    }
    // 1 for a NaN, whose bits are not the same everywhere: for where they can be seen
    const number = t => {
      const k = all.length + (t === F64);
      return t === F32 || t === F64 ? [tee(k), t === F64 ? f64(1) : f32(1), get(k), get(k), O[`${name(t)}_eq`], O.select] : [];
    };
    // a divisor that is not 0 most of the time, and a number that is converted without a trap
    const right = (op, n, t, d) => (tame && /^(div|rem)/.test(op) && t !== F32 && t !== F64 ? [expr(t, d + 1), t === I32 ? i32(6) : i64(6), O[`${n}_and`], t === I32 ? i32(1) : i64(1), O[`${n}_or`]] : expr(t, d + 1));
    function expr(t, d) {
      const n = name(t), have = of(t);
      if (d > 5 || --room < 0) return have.length && rnd() % 3 ? get(pick(have)) : constant(t);
      if (t === V128 && rnd() % 8 && room > 0) return rnd() % 4 || !have.length ? vector(d) : [expr(t, d + 1), tee(pick(have))];
      if (vectors && t !== V128 && rnd() % 12 === 0) return t === I32 && rnd() % 3 ? [expr(V128, d + 1), rnd() % 2 ? V(pick(VI)) : rnd() % 2 ? V(pick([21, 22]), rnd() % 16) : V(pick([24, 25]), rnd() % 8)] : [expr(V128, d + 1), V(...lanes(t))];
      if (t === V128) return rnd() % 3 ? [expr(t, d + 1), expr(t, d + 1), expr(I32, d + 1), O.select] : iff2(t, d);
      switch (rnd() % 16) {
        case 0: return constant(t);
        case 1: case 2: case 3: return have.length ? get(pick(have)) : constant(t);
        case 4: return gget(globals[T.indexOf(t)]);
        case 5: return [addr(d), O[`${n}_load`](pick([0, 1, 4, 8, 100, 65500]))];
        case 6: return [expr(t, d + 1), expr(t, d + 1), expr(I32, d + 1), O.select];
        case 7: return iff2(t, d);
        case 8: return have.length ? [expr(t, d + 1), tee(pick(have))] : constant(t);
        case 9: {
          const c = funcs.filter(f => f.result === t);
          if (!c.length) return constant(t);
          const f = pick(c), a = f.params.map(p => expr(p, d + 1));
          return rnd() % 2 ? [burn, a, call(f.i)] : [burn, a, i32(f.slot), callInd(f.type)];
        }
        case 10: return convert(t, d);
        case 11: return t === I32 && rnd() % 4 === 0 ? (rnd() % 2 ? memSize : [i32(rnd() % 2), memGrow]) : block(t, stats(rnd() % 3, d + 1), expr(t, d + 1));
        case 12: if (t === I32 || t === I64) return [expr(t, d + 1), O[`${n}_${pick(['clz', 'ctz', 'popcnt', 'extend8_s', 'extend16_s'])}`]];
          return [expr(t, d + 1), O[`${n}_${pick(['abs', 'neg', 'ceil', 'floor', 'trunc', 'nearest', 'sqrt'])}`]];
        case 13: if (t === I32) {
          const s = pick(T), q = name(s);
          return [expr(s, d + 1), expr(s, d + 1), O[`${q}_${pick(s === I32 || s === I64 ? ['eq', 'ne', 'lt_s', 'lt_u', 'gt_s', 'gt_u', 'le_s', 'le_u', 'ge_s', 'ge_u']
            : ['eq', 'ne', 'lt', 'gt', 'le', 'ge'])}`]];
        } // falls through
        default: {
          const ops = t === I32 || t === I64 ? [...ALL, 'and', 'or', 'xor', 'shl', 'shr_s', 'shr_u', 'rotl', 'rotr', 'div_s', 'div_u', 'rem_s', 'rem_u']
            : [...ALL, 'div', 'min', 'max', 'copysign'];
          const op = pick(ops);
          return [expr(t, d + 1), right(op, n, t, d), op === 'copysign' ? number(t) : [], O[`${n}_${op}`]];
        }
      }
    }
    const iff2 = (t, d) => [expr(I32, d + 1), iff(t, [stats(rnd() % 3, d + 1), expr(t, d + 1)], [stats(rnd() % 3, d + 1), expr(t, d + 1)])];
    function convert(t, d) {
      const s = pick({ [I32]: [I64, F32, F64], [I64]: [I32, F32, F64], [F32]: [I32, I64, F64], [F64]: [I32, I64, F32] }[t]), e = expr(s, d + 1), u = pick(['s', 'u']);
      if (t === I32 && s === I64) return [e, O.i32_wrap_i64];
      if (t === I64 && s === I32) return [e, O[`i64_extend_i32_${u}`]];
      if (t === F32 && s === F64) return [e, O.f32_demote_f64];
      if (t === F64 && s === F32) return [e, O.f64_promote_f32];
      if (t === F32 || t === F64) return [e, O[`${name(t)}_convert_${name(s)}_${u}`]];
      return [e, O[`${name(t)}_trunc_${rnd() % (tame ? 30 : 4) ? 'sat_' : ''}${name(s)}_${u}`]];
    }
    function stats(n, d) {
      const out = [];
      for (let i = 0; i < n && room > 0; i++) {
        const t = pick(T), have = of(t);
        if (vectors && rnd() % 5 === 0) {
          const v = of(V128), k = rnd() % 4;
          if (rnd() % 3) out.push(expr(V128, d), set(pick(v)));
          else out.push(addr(d), expr(V128, d), rnd() % 2 ? vstore(pick([0, 5, 64])) : vload(88 + k, rnd() % 32, rnd() % (16 >> k)));
          continue;
        }
        switch (rnd() % 9) {
          case 0: case 1: if (have.length) out.push(expr(t, d), set(pick(have))); break;
          case 2: out.push(addr(d), expr(t, d), number(t), O[`${name(t)}_store`](pick([0, 2, 4, 8, 60]))); break;
          case 3: out.push(expr(t, d), gset(globals[T.indexOf(t)])); break;
          case 4: out.push(expr(I32, d), iff(undefined, stats(1 + (rnd() % 3), d + 1), rnd() % 2 ? stats(1 + (rnd() % 3), d + 1) : undefined)); break;
          case 5: if (d < 4) out.push(loop(undefined, burn, stats(1 + (rnd() % 4), d + 1), expr(I32, d + 1), i32(7), O.i32_and, brIf(0))); break;
          case 6: if (d < 4) out.push(block(undefined, block(undefined, expr(I32, d + 1), brTable([0, 1, 0], 1), []), stats(1 + (rnd() % 2), d + 1), rnd() % 3 ? [] : br(0))); break;
          case 7: out.push(i32(rnd() % 5000), expr(I32, d), i32(rnd() % 300), rnd() % 2 ? memFill : [i32(0xfff), O.i32_and, memCopy]); break;
          default: out.push(addr(d), expr(I32, d), pick([O.i32_store8, O.i32_store16])(rnd() % 8));
        }
      }
      return out;
    }
    const code = [stats(2 + (rnd() % 8), 0)], next = funcs.filter(f => f.result === result);
    room = Math.max(room, 20);
    if (next.length && rnd() % 2) {
      const f = pick(next);
      code.push(burn, f.params.map(p => expr(p, 1)), rnd() % 2 ? rcall(f.i) : [i32(f.slot), rcallInd(f.type)]);
    } else {
      code.push(expr(result, 0));
    }
    const i = m.func(params, [result], [...locals, F32, F64, ...(vectors ? [V128] : [])], code, `f${k}`);
    funcs.push({ i, slot: k, type: m.type(params, [result]), params, result });
  }
  m.table(FUNCREF, nf);
  m.elem(i32(0), funcs.map(f => f.i));
  return { m, funcs, rnd };
}

function digest(h, x) {
  for (const b of x) h = Math.imul(h ^ b, 16777619) >>> 0;
  return h;
}
const text = v => (typeof v === 'number' && v !== v ? 'NaN' : Object.is(v, -0) ? '-0' : String(v));

for (let seed = from; seed < from + count; seed++) {
  const { m, funcs, rnd } = build(seed), bytes = m.bytes();
  if (damage) {
    for (let k = 0; k < 40; k++) {
      const b = bytes.slice();
      for (let j = 1 + (rnd() % 3); j > 0; j--) b[8 + (rnd() % (b.length - 8))] = rnd() & 255;
      let e;
      // the fuel is not to be relied on: only the start of an instance runs
      try { e = new WebAssembly.Instance(new WebAssembly.Module(b), {}).exports; } catch (x) { if (x instanceof SyntaxError) throw x; }
      void e;
    }
    if (seed % 100 === 0) console.log(`seed ${seed}`);
    continue;
  }
  const out = [];
  let e;
  try {
    e = new WebAssembly.Instance(new WebAssembly.Module(bytes)).exports;
  } catch (x) {
    console.log(`${seed}: ${x}`);
    continue;
  }
  for (const [k, f] of funcs.entries())
    for (let t = 0; t < 4; t++) {
      e.fuel.value = 3000;
      const a = f.params.map(p => { if (p === V128) return 0; const v = rnd() % 4 ? (rnd() % 300) - 100 : rnd() | 0; return p === I64 ? BigInt(v) * (rnd() % 2 ? 1n : 4294967299n) : v / (p === I32 ? 1 : 4); });
      try {
        out.push(text(e[`f${k}`](...a)));
      } catch (x) {
        out.push(x instanceof WebAssembly.RuntimeError ? x.message : x.constructor.name);
      }
    }
  // Memory itself is not compared: the bits of a NaN in it are not the same everywhere.
  let h = digest(2166136261, [e.mem.buffer.byteLength >>> 16]);
  h = digest(h, flat(T.slice(0, 2).map(t => [...text(e[`g${name(t)}`].value)].map(c => c.charCodeAt(0)))));
  console.log(`${seed}: ${out.join(' ')} ${h.toString(16)}`);
}
