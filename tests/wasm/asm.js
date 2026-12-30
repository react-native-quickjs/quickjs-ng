// A small assembler: WebAssembly modules as byte arrays, for the tests in this directory.
//
//   const m = new Mod();
//   m.func([I32, I32], [I32], [], [get(0), get(1), O.i32_add], "add");
//   new WebAssembly.Instance(new WebAssembly.Module(m.bytes())).exports.add(1, 2);
//
// Code is nested arrays of bytes; Mod.func puts the final `end` behind it.

export const I32 = 0x7f, I64 = 0x7e, F32 = 0x7d, F64 = 0x7c, V128 = 0x7b, FUNCREF = 0x70, EXTERNREF = 0x6f, EXNREF = 0x69;
export const FUNC = 0, TABLE = 1, MEMORY = 2, GLOBAL = 3, TAG = 4;

export function u32(v) {
  const r = [];
  v >>>= 0;
  do {
    r.push((v & 0x7f) | (v > 0x7f ? 0x80 : 0));
    v >>>= 7;
  } while (v !== 0);
  return r;
}
export function s64(v) {
  const r = [];
  v = BigInt.asIntN(64, BigInt(v));
  for (;;) {
    const b = Number(v & 0x7fn);
    v >>= 7n;
    if ((v === 0n && !(b & 0x40)) || (v === -1n && b & 0x40)) {
      r.push(b);
      return r;
    }
    r.push(b | 0x80);
  }
}
export const u64 = v => {
  const r = [];
  for (v = BigInt(v); v > 127n; v >>= 7n) r.push(Number(v & 0x7fn) | 0x80);
  return [...r, Number(v)];
};
export const s32 = v => s64(v | 0);
const text = s => {
  const r = [];
  for (const c of s) {
    const k = c.codePointAt(0);
    if (k < 0x80) r.push(k);
    else if (k < 0x800) r.push(0xc0 | (k >> 6), 0x80 | (k & 63));
    else if (k < 0x10000) r.push(0xe0 | (k >> 12), 0x80 | ((k >> 6) & 63), 0x80 | (k & 63));
    else r.push(0xf0 | (k >> 18), 0x80 | ((k >> 12) & 63), 0x80 | ((k >> 6) & 63), 0x80 | (k & 63));
  }
  return r;
};
export const str = s => { const b = text(s); return [u32(b.length), b]; };
const push = (out, x) => {
  if (typeof x === 'number') out.push(x);
  else for (const y of x) push(out, y);
  return out;
};
export const flat = x => push([], x);
export const vec = list => [u32(list.length), list];

const f32b = v => [...new Uint8Array(new Float32Array([v]).buffer)];
const f64b = v => [...new Uint8Array(new Float64Array([v]).buffer)];

// ---- instructions ----

export const O = { unreachable: 0x00, nop: 0x01, else: 0x05, end: 0x0b, return: 0x0f, drop: 0x1a, select: 0x1b };
`i32_eqz i32_eq i32_ne i32_lt_s i32_lt_u i32_gt_s i32_gt_u i32_le_s i32_le_u i32_ge_s i32_ge_u
 i64_eqz i64_eq i64_ne i64_lt_s i64_lt_u i64_gt_s i64_gt_u i64_le_s i64_le_u i64_ge_s i64_ge_u
 f32_eq f32_ne f32_lt f32_gt f32_le f32_ge f64_eq f64_ne f64_lt f64_gt f64_le f64_ge
 i32_clz i32_ctz i32_popcnt i32_add i32_sub i32_mul i32_div_s i32_div_u i32_rem_s i32_rem_u i32_and i32_or i32_xor i32_shl i32_shr_s i32_shr_u i32_rotl i32_rotr
 i64_clz i64_ctz i64_popcnt i64_add i64_sub i64_mul i64_div_s i64_div_u i64_rem_s i64_rem_u i64_and i64_or i64_xor i64_shl i64_shr_s i64_shr_u i64_rotl i64_rotr
 f32_abs f32_neg f32_ceil f32_floor f32_trunc f32_nearest f32_sqrt f32_add f32_sub f32_mul f32_div f32_min f32_max f32_copysign
 f64_abs f64_neg f64_ceil f64_floor f64_trunc f64_nearest f64_sqrt f64_add f64_sub f64_mul f64_div f64_min f64_max f64_copysign
 i32_wrap_i64 i32_trunc_f32_s i32_trunc_f32_u i32_trunc_f64_s i32_trunc_f64_u i64_extend_i32_s i64_extend_i32_u
 i64_trunc_f32_s i64_trunc_f32_u i64_trunc_f64_s i64_trunc_f64_u
 f32_convert_i32_s f32_convert_i32_u f32_convert_i64_s f32_convert_i64_u f32_demote_f64
 f64_convert_i32_s f64_convert_i32_u f64_convert_i64_s f64_convert_i64_u f64_promote_f32
 i32_reinterpret_f32 i64_reinterpret_f64 f32_reinterpret_i32 f64_reinterpret_i64
 i32_extend8_s i32_extend16_s i64_extend8_s i64_extend16_s i64_extend32_s`
  .split(/\s+/).forEach((n, i) => { O[n] = 0x45 + i; });
`i32_trunc_sat_f32_s i32_trunc_sat_f32_u i32_trunc_sat_f64_s i32_trunc_sat_f64_u
 i64_trunc_sat_f32_s i64_trunc_sat_f32_u i64_trunc_sat_f64_s i64_trunc_sat_f64_u`
  .split(/\s+/).forEach((n, i) => { O[n] = [0xfc, i]; });

// Loads and stores: O.i32_load(offset, align) after the address, O.i32_store(offset, align) after address and value.
`i32_load:2 i64_load:3 f32_load:2 f64_load:3 i32_load8_s:0 i32_load8_u:0 i32_load16_s:1 i32_load16_u:1
 i64_load8_s:0 i64_load8_u:0 i64_load16_s:1 i64_load16_u:1 i64_load32_s:2 i64_load32_u:2
 i32_store:2 i64_store:3 f32_store:2 f64_store:3 i32_store8:0 i32_store16:1 i64_store8:0 i64_store16:1 i64_store32:2`
  .split(/\s+/).forEach((s, i) => {
    const [n, a] = s.split(':');
    O[n] = (off = 0, align = +a) => [0x28 + i, u32(align), u32(off)];
  });

export const i32 = v => [0x41, s32(v)];
export const i64 = v => [0x42, s64(v)];
// Atomic operations by their numbers; the memory and its offset, and `align` when it is not the right one.
const atomicLog = op => (op === 2 ? 3 : op < 0x10 ? 2 : [2, 3, 0, 1, 0, 1, 2][(op - 0x10) % 7]);
export const atomic = (op, off = 0, mem = 0, align = atomicLog(op)) => [0xfe, u32(op), mem ? [0x40 | align, u32(mem)] : align, u64(off)];
export const fence = [0xfe, 3, 0];
export const f32 = v => [0x43, f32b(v)];
export const f64 = v => [0x44, f64b(v)];
export const f32bits = v => [0x43, v & 255, (v >>> 8) & 255, (v >>> 16) & 255, v >>> 24];
export const f64bits = v => {
  const r = [0x44];
  for (let i = 0n; i < 64n; i += 8n) r.push(Number((BigInt.asUintN(64, v) >> i) & 255n));
  return r;
};
export const v128 = b => [0xfd, 12, [...b]];              // 16 bytes
export const V = (op, ...imm) => [0xfd, u32(op), ...imm];    // a vector operation by its number
export const vload = (op = 0, off = 0, lane = []) => [0xfd, u32(op), 0, u32(off), lane], vstore = (off = 0) => [0xfd, 11, 0, u32(off)];
export const get = i => [0x20, u32(i)], set = i => [0x21, u32(i)], tee = i => [0x22, u32(i)];
export const gget = i => [0x23, u32(i)], gset = i => [0x24, u32(i)];
export const tget = i => [0x25, u32(i)], tset = i => [0x26, u32(i)];
export const call = i => [0x10, u32(i)];
export const callInd = (type, table = 0) => [0x11, u32(type), u32(table)];
export const rcall = i => [0x12, u32(i)], rcallInd = (type, table = 0) => [0x13, u32(type), u32(table)];     // calls that return for the function
export const br = i => [0x0c, u32(i)], brIf = i => [0x0d, u32(i)];
export const brTable = (list, other) => [0x0e, vec(list.map(u32)), u32(other)];
// The type of a block: nothing, a value type, or the index of a function type as { type: n }.
const bt = t => (t === undefined ? 0x40 : t.type !== undefined ? s64(t.type) : t);
export const block = (t, ...code) => [0x02, bt(t), code, 0x0b];
export const loop = (t, ...code) => [0x03, bt(t), code, 0x0b];
export const iff = (t, then, other) => [0x04, bt(t), then, other === undefined ? [] : [0x05, other], 0x0b];
// Exceptions. A clause is catchTag(tag, label), catchTagRef(tag, label), catchAll(label) or catchAllRef(label).
export const throwTag = t => [0x08, u32(t)], throwRef = 0x0a;
export const catchTag = (t, l) => [0, u32(t), u32(l)], catchTagRef = (t, l) => [1, u32(t), u32(l)], catchAll = l => [2, u32(l)], catchAllRef = l => [3, u32(l)];
export const tryTable = (t, clauses, ...code) => [0x1f, bt(t), vec(clauses), code, 0x0b];
// The older form: handlers are [tag, code] or [undefined, code] for all; or a label to delegate to.
export const tryOld = (t, code, ...handlers) => [0x06, bt(t), code, handlers.map(([tag, c]) => [tag === undefined ? 0x19 : [0x07, u32(tag)], c]), 0x0b];
export const tryDelegate = (t, code, l) => [0x06, bt(t), code, 0x18, u32(l)];
export const rethrow = l => [0x09, u32(l)];
export const selectT = t => [0x1c, 1, t];
export const memSize = [0x3f, 0], memGrow = [0x40, 0];
// the same for memory `m`: an access is the instruction, how it is aligned and the offset
export const inMem = (m, op, align = 0, off = 0) => [op, 0x40 | align, u32(m), u64(off)], sizeOf = m => [0x3f, u32(m)], growOf = m => [0x40, u32(m)];
export const initOf = (m, seg) => [0xfc, 8, u32(seg), u32(m)], copyOf = (to, from) => [0xfc, 10, u32(to), u32(from)], fillOf = m => [0xfc, 11, u32(m)];
export const memInit = seg => [0xfc, 8, u32(seg), 0], dataDrop = seg => [0xfc, 9, u32(seg)];
export const memCopy = [0xfc, 10, 0, 0], memFill = [0xfc, 11, 0];
export const tabInit = (seg, t = 0) => [0xfc, 12, u32(seg), u32(t)], elemDrop = seg => [0xfc, 13, u32(seg)];
export const tabCopy = (d = 0, s = 0) => [0xfc, 14, u32(d), u32(s)];
export const tabGrow = t => [0xfc, 15, u32(t)], tabSize = t => [0xfc, 16, u32(t)], tabFill = t => [0xfc, 17, u32(t)];
// Types: a reference to type `i` of the module, or to a kind of things by its byte; never null, or maybe. And the null of such a type.
export const NOFUNC = 0x73, NOEXTERN = 0x72, NOEXN = 0x74;
const heap = i => (i >= 0x40 && i < 0x80 ? i : s64(i));
export const ref = i => [0x64, heap(i)], refOrNull = i => [0x63, heap(i)], nullOf = i => [0xd0, heap(i)];
export const callRef = i => [0x14, u32(i)], rcallRef = i => [0x15, u32(i)];
export const refAsNonNull = 0xd4, brOnNull = i => [0xd5, u32(i)], brOnNonNull = i => [0xd6, u32(i)];
// Structs and arrays
export const ANYREF = 0x6e, EQREF = 0x6d, I31REF = 0x6c, STRUCTREF = 0x6b, ARRAYREF = 0x6a, NONE = 0x71, I8 = 0x78, I16 = 0x77;
export const mut = type => ({ mut: type });
const field = f => (f.mut !== undefined ? [f.mut, 1] : [f, 0]);
export const gc = (op, ...args) => [0xfb, op, args.map(u32)];
export const structNew = t => gc(0, t), structDefault = t => gc(1, t), structGet = (t, i) => gc(2, t, i), structGetS = (t, i) => gc(3, t, i), structGetU = (t, i) => gc(4, t, i);
export const structSet = (t, i) => gc(5, t, i), arrayNew = t => gc(6, t), arrayDefault = t => gc(7, t), arrayFixed = (t, n) => gc(8, t, n), arrayData = (t, d) => gc(9, t, d);
export const arrayElem = (t, e) => gc(10, t, e), arrayGet = t => gc(11, t), arrayGetS = t => gc(12, t), arrayGetU = t => gc(13, t), arraySet = t => gc(14, t), arrayLen = gc(15);
export const arrayFill = t => gc(16, t), arrayCopy = (a, b) => gc(17, a, b), arrayInitData = (t, d) => gc(18, t, d), arrayInitElem = (t, e) => gc(19, t, e);
export const refTest = i => [0xfb, 20, heap(i)], refTestNull = i => [0xfb, 21, heap(i)], refCast = i => [0xfb, 22, heap(i)], refCastNull = i => [0xfb, 23, heap(i)];
// from and to: types of ref() or refOrNull()
const onCast = op => (l, from, to) => [0xfb, op, (from[0] === 0x63 ? 1 : 0) | (to[0] === 0x63 ? 2 : 0), u32(l), from[1], to[1]];
export const brOnCast = onCast(24), brOnCastFail = onCast(25);
export const toAny = gc(26), toExtern = gc(27), refI31 = gc(28), i31GetS = gc(29), i31GetU = gc(30), refEq = 0xd3;
export const refNull = t => [0xd0, t], refIsNull = 0xd1, refFunc = i => [0xd2, u32(i)];

// ---- modules ----

// `wide`: the addresses are i64; or a sum of WIDE and SHARED
export const SHARED = 2, WIDE = 4;
const limits = (min, max, wide) => [(max === undefined ? 0 : 1) | (typeof wide === 'number' ? wide : wide ? WIDE : 0), u64(min), max === undefined ? [] : u64(max)];

export class Mod {
  constructor() {
    this.types = [];
    this.imports = [];
    this.n = [0, 0, 0, 0, 0];                       // of each kind, with the imported ones
    this.funcs = [];
    this.tables = [];
    this.mems = [];
    this.globals = [];
    this.tags = [];
    this.exports = [];
    this.elems = [];
    this.datas = [];
    this.customs = [];
    this.startAt = undefined;
    this.count = false;
  }
  type(params, results) {
    const t = flat([0x60, vec(params), vec(results)]), key = String(t);
    let i = 0;
    for (const x of this.types) {
      if (String(x) === key) return i;
      i += x.many ?? 1;
    }
    this.types.push(t);
    return i;
  }
  // Types that know each other: a list of { params, results }, { fields } or { array }, with { sup, open }. Returns the number of the first one.
  // A field is a type, or mut(type).
  rec(list) {
    const first = this.types.reduce((n, t) => n + (t.many ?? 1), 0);
    const t = [0x4e, vec(list.map(({ params = [], results = [], fields, array, sup, open }) =>
      [sup !== undefined || open ? [open ? 0x50 : 0x4f, vec(sup === undefined ? [] : [u32(sup)])] : [],
        fields ? [0x5f, vec(fields.map(field))] : array ? [0x5e, field(array)] : [0x60, vec(params), vec(results)]]))];
    t.many = list.length;
    this.types.push(t);
    return first;
  }
  import(mod, name, kind, desc) {
    this.imports.push([str(mod), str(name), kind, desc]);
    return this.n[kind]++;
  }
  importFunc(mod, name, params, results) { return this.import(mod, name, FUNC, u32(this.type(params, results))); }
  importTable(mod, name, type, min, max, wide) { return this.import(mod, name, TABLE, [type, limits(min, max, wide)]); }
  importMemory(mod, name, min, max, wide) { return this.import(mod, name, MEMORY, limits(min, max, wide)); }
  importGlobal(mod, name, type, mut) { return this.import(mod, name, GLOBAL, [type, mut ? 1 : 0]); }
  importTag(mod, name, params) { return this.import(mod, name, TAG, [0, u32(this.type(params, []))]); }
  // `locals`: a list of types. The code may use the function's own number, which is what is returned.
  func(params, results, locals, code, name) {
    return this.funcOf(this.type(params, results), locals, code, name);
  }
  // one whose type is number `type`
  funcOf(type, locals, code, name) {
    const i = this.n[FUNC]++;
    this.funcs.push({ type, locals, code });
    if (name !== undefined) this.export(name, FUNC, i);
    return i;
  }
  table(type, min, max, name, wide) {
    this.tables.push([type, limits(min, max, wide)]);
    if (name !== undefined) this.export(name, TABLE, this.n[TABLE]);
    return this.n[TABLE]++;
  }
  memory(min, max, name, wide) {
    this.mems.push(limits(min, max, wide));
    if (name !== undefined) this.export(name, MEMORY, this.n[MEMORY]);
    return this.n[MEMORY]++;
  }
  global(type, mut, init, name) {
    this.globals.push([type, mut ? 1 : 0, init, 0x0b]);
    if (name !== undefined) this.export(name, GLOBAL, this.n[GLOBAL]);
    return this.n[GLOBAL]++;
  }
  tag(params, name) {
    this.tags.push([0, u32(this.type(params, []))]);
    if (name !== undefined) this.export(name, TAG, this.n[TAG]);
    return this.n[TAG]++;
  }
  export(name, kind, i) { this.exports.push([str(name), kind, u32(i)]); return this; }
  start(i) { this.startAt = i; return this; }
  // functions by number, at a constant offset in table 0
  elem(at, funcs) { this.elems.push([0, at, 0x0b, vec(funcs.map(u32))]); return this.elems.length - 1; }
  elemPassive(funcs) { this.elems.push([1, 0, vec(funcs.map(u32))]); return this.elems.length - 1; }
  elemDeclared(funcs) { this.elems.push([3, 0, vec(funcs.map(u32))]); return this.elems.length - 1; }
  // expressions of a type; without `at` a passive segment
  elemExprs(type, exprs, table, at) {
    const v = vec(exprs.map(e => [e, 0x0b]));
    this.elems.push(at === undefined ? [5, type, v] : [6, u32(table), at, 0x0b, type, v]);
    return this.elems.length - 1;
  }
  data(at, bytes, mem = 0) {
    const b = typeof bytes === 'string' ? text(bytes) : [...bytes];
    this.datas.push(at === undefined ? [1, vec(b)] : [mem ? [2, u32(mem)] : 0, at, 0x0b, vec(b)]);
    return this.datas.length - 1;
  }
  custom(name, bytes) { this.customs.push([str(name), bytes]); return this; }
  bytes() {
    const out = [0, 0x61, 0x73, 0x6d, 1, 0, 0, 0];
    const section = (id, body) => { const b = flat(body); push(out, [id, u32(b.length), b]); };
    const list = (id, v) => { if (v.length) section(id, vec(v)); };
    list(1, this.types);
    list(2, this.imports);
    list(3, this.funcs.map(f => u32(f.type)));
    list(4, this.tables);
    list(5, this.mems);
    list(13, this.tags);
    list(6, this.globals);
    list(7, this.exports);
    if (this.startAt !== undefined) section(8, u32(this.startAt));
    list(9, this.elems);
    if (this.count || this.datas.some(d => d[0] === 1)) section(12, u32(this.datas.length));
    list(10, this.funcs.map(f => {
      const runs = [];
      for (const t of f.locals) {
        if (runs.length && runs[runs.length - 1][1] === t) runs[runs.length - 1][0]++;
        else runs.push([1, t]);
      }
      const b = flat([vec(runs.map(([n, t]) => [u32(n), t])), f.code, 0x0b]);
      return [u32(b.length), b];
    }));
    list(11, this.datas);
    for (const [n, b] of this.customs) section(0, [n, [...b]]);
    return new Uint8Array(out);
  }
  module() { return new WebAssembly.Module(this.bytes()); }
  make(imports) { return new WebAssembly.Instance(this.module(), imports).exports; }
}
