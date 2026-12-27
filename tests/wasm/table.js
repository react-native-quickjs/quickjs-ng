// Tables: call_indirect, get and set, grow, fill, copy, init, tables that are shared.
import { Mod, O, I32, I64, FUNCREF, EXTERNREF, i32, get, callInd, tget, tset, tabInit, elemDrop, tabCopy, tabGrow, tabSize, tabFill, refNull,
  refIsNull, refFunc, iff } from './asm.js';
import { eq, same, ok, traps, throws, done } from './lib.js';

const BAD = 'null function or function signature mismatch', OUT = 'table index is out of bounds', ACC = 'table access out of bounds';

{
  const m = new Mod(), ii = m.type([I32], [I32]);
  const f = [0, 1, 2, 3].map(k => m.func([I32], [I32], [], [get(0), i32(k + 10), O.i32_mul]));
  const other = m.func([I32, I32], [I32], [], [get(0), get(1), O.i32_sub]);
  const long = m.func([I64], [I32], [], [i32(1)]);
  m.table(FUNCREF, 10, 20, 'tab');
  m.elem(i32(1), f);
  m.elem(i32(6), [other, long]);
  m.func([I32, I32], [I32], [], [get(1), get(0), callInd(ii)], 'call');
  m.func([I32, I32, I32], [I32], [], [get(1), get(2), get(0), callInd(m.type([I32, I32], [I32]))], 'call2');
  m.func([I32], [I32], [], [i32(5), i32(2), callInd(ii), get(0), O.i32_add], 'known');
  // the same shape with another number in the module is the same type
  m.types.push([...m.types[ii]]);
  m.func([I32, I32], [I32], [], [get(1), get(0), callInd(m.types.length - 1)], 'call3');
  const e = m.make();
  for (let i = 0; i < 4; i++) {
    eq(e.call(i + 1, 7), 7 * (i + 10), 'call_indirect');
    eq(e.call3(i + 1, 7), 7 * (i + 10), 'call_indirect, equal type');
  }
  eq(e.call2(6, 9, 4), 5);
  eq(e.known(1), 56);
  for (const i of [0, 5, 6, 7, 8, 9]) traps(() => e.call(i, 1), BAD, `entry ${i}`);
  for (const i of [10, 11, -1, 0x7fffffff, -0x80000000]) traps(() => e.call(i, 1), OUT, `entry ${i}`);
  eq(e.tab.length, 10);
  eq(e.tab.get(0), null);
  eq(e.tab.get(1)(3), 30);
  ok(e.tab.get(1) === e.tab.get(1), 'one object for a function');
  throws(() => e.tab.get(10), RangeError);
  e.tab.set(0, e.tab.get(4));
  eq(e.call(0, 2), 26);
  e.tab.set(0, null);
  traps(() => e.call(0, 1), BAD);
  throws(() => e.tab.set(0, () => 1), TypeError);
  throws(() => e.tab.set(10, null), RangeError);
  eq(e.tab.grow(3), 10);
  traps(() => e.call(12, 1), BAD);
  eq(e.tab.grow(2, e.tab.get(2)), 13);
  eq(e.call(14, 2), 22);
  throws(() => e.tab.grow(6), RangeError);
  eq(e.tab.length, 15);
}

// the operations on tables, for both kinds of references
{
  const m = new Mod();
  m.table(FUNCREF, 4, 100);
  const x = m.table(EXTERNREF, 5, 12, 'x'), y = m.table(EXTERNREF, 3, undefined, 'y');
  const f = [0, 1, 2].map(k => m.func([], [I32], [], [i32(k + 1)]));
  const seg = m.elemPassive([f[0], f[1], f[2], f[1]]);
  const v = m.type([], [I32]);
  m.func([I32], [I32], [], [get(0), callInd(v)], 'call');
  m.func([I32, I32, I32], [], [], [get(0), get(1), get(2), tabInit(seg)], 'init');
  m.func([], [], [], [elemDrop(seg)], 'drop');
  m.func([I32, I32, I32], [], [], [get(0), get(1), get(2), tabCopy()], 'copy');
  m.func([I32, EXTERNREF], [], [], [get(0), get(1), tset(x)], 'xset');
  m.func([I32], [EXTERNREF], [], [get(0), tget(x)], 'xget');
  m.func([EXTERNREF, I32], [I32], [], [get(0), get(1), tabGrow(x)], 'xgrow');
  m.func([], [I32], [], [tabSize(x)], 'xsize');
  m.func([I32, EXTERNREF, I32], [], [], [get(0), get(1), get(2), tabFill(x)], 'xfill');
  m.func([I32, I32, I32], [], [], [get(0), get(1), get(2), tabCopy(y, x)], 'xtoy');
  m.func([I32, I32, I32], [], [], [get(0), get(1), get(2), tabCopy(x, x)], 'xtox');
  m.func([I32], [I32], [], [get(0), tget(x), refIsNull], 'isnull');
  m.func([I32, I32], [], [], [get(0), get(1), iff(FUNCREF, refFunc(f[2]), refNull(FUNCREF)), tset(0)], 'fset');
  const e = m.make();
  e.init(0, 1, 3);
  same([0, 1, 2].map(e.call), [2, 3, 2], 'table.init');
  traps(() => e.init(2, 0, 3), ACC);
  traps(() => e.init(0, 2, 3), ACC);
  e.copy(1, 0, 3);
  same([0, 1, 2, 3].map(e.call), [2, 2, 3, 2], 'table.copy upwards');
  e.copy(0, 2, 2);
  same([0, 1, 2, 3].map(e.call), [3, 2, 3, 2], 'table.copy downwards');
  traps(() => e.copy(0, 3, 2), ACC);
  e.init(4, 4, 0);
  e.drop();
  traps(() => e.init(0, 0, 1), ACC);
  e.init(0, 0, 0);
  e.fset(0, 1);
  eq(e.call(0), 3);
  e.fset(0, 0);
  traps(() => e.call(0), BAD);

  const o = { name: 'o' }, s = Symbol('s');
  eq(e.isnull(0), 1);
  e.xset(0, o);
  e.xset(1, 'text');
  e.xset(2, undefined);
  e.xset(3, s);
  e.xset(4, 1.5);
  same([0, 1, 2, 3, 4].map(e.xget), [o, 'text', undefined, s, 1.5], 'externref table');
  same([0, 1, 2, 3, 4].map(i => e.x.get(i)), [o, 'text', undefined, s, 1.5], 'the same from outside');
  eq(e.isnull(2), 0, 'undefined is not the null reference');
  traps(() => e.xget(5), OUT);
  traps(() => e.xset(-1, 1), OUT);
  eq(e.xgrow(o, 3), 5);
  eq(e.xsize(), 8);
  eq(e.xget(7), o);
  eq(e.xgrow(o, 5), -1);
  eq(e.xgrow(o, -1), -1);
  e.xfill(5, 'f', 3);
  same([4, 5, 6, 7].map(e.xget), [1.5, 'f', 'f', 'f'], 'table.fill');
  traps(() => e.xfill(6, 1, 3), ACC);
  eq(e.xget(6), 'f', 'a fill that trapped wrote nothing');
  e.xtox(1, 0, 4);
  same([0, 1, 2, 3, 4].map(e.xget), [o, o, 'text', undefined, s], 'table.copy in one table');
  e.xtoy(0, 1, 3);
  same([0, 1, 2].map(i => e.y.get(i)), [o, 'text', undefined], 'table.copy between tables');
  e.x.set(0);
  eq(e.xget(0), undefined, 'set without a value');
}

// a table two instances share: the functions keep their own instance
{
  const tab = new WebAssembly.Table({ element: 'anyfunc', initial: 2 });
  const m = new Mod(), v = m.type([], [I32]);
  m.importTable('e', 't', FUNCREF, 1);
  m.importGlobal('e', 'n', I32, false);
  const f = m.func([], [I32], [], [0x23, 0], undefined);
  m.func([I32], [], [], [get(0), refFunc(f), tset(0)], 'put');
  m.func([I32], [I32], [], [get(0), callInd(v)], 'call');
  m.elemDeclared([f]);
  const mod = m.module(), a = new WebAssembly.Instance(mod, { e: { t: tab, n: 1 } }).exports;
  let b = new WebAssembly.Instance(mod, { e: { t: tab, n: 2 } }).exports;
  a.put(0);
  b.put(1);
  same([a.call(0), a.call(1), b.call(0), b.call(1)], [1, 2, 1, 2], 'shared table');
  b = null;
  eq(a.call(1), 2, 'the table keeps the instance');
  tab.grow(1, tab.get(1));
  eq(a.call(2), 2);
}
// a value that is left out: the default of the type, if it has one
{
  const NOEXTERN = 0x72, m = new Mod();
  m.table(EXTERNREF, 0, 9, 'any');
  m.table([0x63, NOEXTERN], 0, 9, 'none');
  m.func([], [I32], [], [i32(0), tget(1), refIsNull], 'isNull');
  const e = new WebAssembly.Instance(new WebAssembly.Module(m.bytes())).exports;
  e.any.grow(1);
  eq(e.any.get(0), undefined);
  e.none.grow(1);
  eq(e.none.get(0), null);
  eq(e.isNull(), 1);
}

// more elements than there can be: a good module, of which there is no instance
{
  const m = new Mod();
  m.table(FUNCREF, 0xffffffff);
  m.func([I32], [], [], [get(0), callInd(m.type([], []))], 'f');
  const mod = new WebAssembly.Module(m.bytes());
  throws(() => new WebAssembly.Instance(mod), RangeError);
}

// indices of 64 bits: all of them, and nothing that is only the same modulo 2 ** 64
{
  const t = new WebAssembly.Table({ element: 'anyfunc', address: 'i64', initial: 1n, maximum: 2n ** 64n - 1n });
  eq(t.get(0n), null);
  for (const i of [2n ** 64n, -1n, '0x10000000000000000', -(2n ** 64n)])
    for (const f of [() => t.get(i), () => t.set(i, null), () => t.grow(i)]) throws(f, TypeError);
  for (const i of [1n, 2n ** 63n, 2n ** 64n - 1n]) throws(() => t.get(i), RangeError);
  throws(() => new WebAssembly.Memory({ address: 'i64', initial: 2n ** 64n }), TypeError);
  throws(() => new WebAssembly.Memory({ address: 'i64', initial: 0n, maximum: 2n ** 64n }), TypeError);
}
done('table');
