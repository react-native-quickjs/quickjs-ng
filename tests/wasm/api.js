// The JavaScript interface itself: arguments, errors, promises, descriptions of modules, property attributes.
import { Mod, O, I32, FUNCREF, get, call } from './asm.js';
import { eq, same, ok, throws, done } from './lib.js';

const W = WebAssembly, { Module, Instance, Memory, Table, Global, CompileError, LinkError, RuntimeError } = W;
const empty = new Mod().bytes();

{
  eq(Object.prototype.toString.call(W), '[object WebAssembly]');
  const d = Object.getOwnPropertyDescriptor(globalThis, 'WebAssembly');
  same([d.enumerable, d.writable, d.configurable], [false, true, true]);
  for (const n of ['Module', 'Instance', 'Memory', 'Table', 'Global']) {
    const C = W[n];
    eq(C.name, n);
    eq(C.length, 1);
    throws(() => C(empty), TypeError, '', `${n} without new`);
    eq(C.prototype[Symbol.toStringTag], `WebAssembly.${n}`);
    ok(!Object.getOwnPropertyDescriptor(W, n).enumerable);
  }
  for (const E of [CompileError, LinkError, RuntimeError]) {
    const e = new E('text', { cause: 1 });
    ok(e instanceof E && e instanceof Error);
    same([e.name, e.message, String(e), e.cause], [E.name, 'text', `${E.name}: text`, 1]);
    ok(E('x') instanceof E, 'without new');
    eq(Object.getPrototypeOf(E), Error);
    eq(typeof e.stack, 'string');
    class Sub extends E {}
    ok(new Sub('y') instanceof E);
  }
}

// bytes come from anything that has some
{
  const buf = empty.buffer, wide = new Uint8Array(empty.length + 7);
  wide.set(empty, 3);
  for (const b of [empty, buf, new DataView(buf), new Uint8Array(wide.buffer, 3, empty.length), new DataView(wide.buffer, 3, empty.length), new Int8Array(buf)]) {
    eq(W.validate(b), true);
    ok(new Module(b) instanceof Module);
  }
  for (const b of [undefined, null, 1, 'x', {}, [0]]) {
    throws(() => W.validate(b), TypeError);
    throws(() => new Module(b), TypeError);
  }
  eq(W.validate(new Uint8Array(0)), false);
  throws(() => new Module(new Uint8Array(0)), CompileError);
  const m = new Module(empty);
  empty.fill(0);
  ok(new Instance(m) instanceof Instance, 'a module has a copy of its bytes');
  empty.set([0, 0x61, 0x73, 0x6d, 1, 0, 0, 0]);
}

// descriptions
{
  const m = new Mod();
  m.importFunc('mod', 'f', [], []);
  m.importMemory('mod', 'm', 1);
  m.importTable('', 'ünï', FUNCREF, 1);
  m.importGlobal('mod', '\u{1f600}', I32, false);
  m.export('ex', 0, 0).export('', 2, 0).export('0', 1, 0).export('\u0000g', 3, 0);
  m.custom('name', [1, 2, 3]).custom('other', []).custom('name', [4]);
  const mod = m.module(), desc = l => JSON.stringify(l);
  eq(desc(Module.imports(mod)), desc([{ module: 'mod', name: 'f', kind: 'function' }, { module: 'mod', name: 'm', kind: 'memory' },
    { module: '', name: 'ünï', kind: 'table' }, { module: 'mod', name: '\u{1f600}', kind: 'global' }]));
  eq(desc(Module.exports(mod)), desc([{ name: 'ex', kind: 'function' }, { name: '', kind: 'memory' }, { name: '0', kind: 'table' }, { name: '\u0000g', kind: 'global' }]));
  const c = Module.customSections(mod, 'name');
  eq(c.length, 2);
  same([...new Uint8Array(c[0]), ...new Uint8Array(c[1])], [1, 2, 3, 4]);
  eq(Module.customSections(mod, 'other')[0].byteLength, 0);
  eq(Module.customSections(mod, 'none').length, 0);
  throws(() => Module.customSections(mod), TypeError);
  throws(() => Module.imports({}), TypeError);
  const e = new Instance(mod, { mod: { f() {}, m: new Memory({ initial: 1 }), '\u{1f600}': 5 }, '': { 'ünï': new Table({ element: 'anyfunc', initial: 1 }) } }).exports;
  eq(Object.getPrototypeOf(e), null);
  ok(Object.isFrozen(e));
  same(Object.keys(e), ['0', 'ex', '', '\u0000g']);
  eq(e['\u0000g'].value, 5);
}

// what is asked of the imports, in order
{
  const m = new Mod(), log = [];
  m.importFunc('a', 'x', [], []);
  m.importFunc('b', 'y', [], []);
  m.importFunc('a', 'z', [], []);
  const mod = m.module();
  const watch = (n, o) => new Proxy(o, { get: (t, k) => { log.push(`${n}.${String(k)}`); return t[k]; } });
  new Instance(mod, watch('', { a: watch('a', { x() {}, z() {} }), b: watch('b', { y() {} }) }));
  same(log, ['.a', 'a.x', '.b', 'b.y', '.a', 'a.z']);
  throws(() => new Instance(mod), TypeError);
  throws(() => new Instance(mod, 1), TypeError);
  throws(() => new Instance(mod, {}), TypeError);
  throws(() => new Instance(mod, { a: { x() {} }, b: 5 }), TypeError);
  throws(() => new Instance(mod, { a: {}, b: {} }), LinkError, 'Import #0 "a" "x"');
  throws(() => new Instance(mod, { a: { x: 1 }, b: {} }), LinkError);
  throws(() => new Instance({}, {}), TypeError);
  throws(() => new Instance(mod, { get a() { throw new RangeError('mine'); } }), RangeError, 'mine');
}

// memories and tables that do not fit an import
{
  const mm = new Mod(), tt = new Mod();
  mm.importMemory('e', 'm', 2, 4);
  tt.importTable('e', 't', FUNCREF, 2, 4);
  const mem = (initial, maximum) => () => mm.make({ e: { m: new Memory({ initial, maximum }) } });
  const tab = (initial, maximum, element = 'anyfunc') => () => tt.make({ e: { t: new Table({ element, initial, maximum }) } });
  mem(2, 4)(); mem(3, 3)(); tab(2, 4)(); tab(4, 4)();
  for (const f of [mem(1, 4), mem(2, 5), mem(2), tab(1, 4), tab(2, 5), tab(2), tab(2, 4, 'externref')]) throws(f, LinkError);
  throws(() => mm.make({ e: { m: {} } }), LinkError);
  throws(() => tt.make({ e: { t: [] } }), LinkError);
}

// descriptors
{
  for (const d of [undefined, 1, {}, { initial: -1 }, { initial: 2 ** 32 }, { initial: 'x' }, { initial: 1, shared: true }]) throws(() => new Memory(d), TypeError);
  same(new Memory({ initial: 1, shared: true, maximum: 2 }).buffer instanceof SharedArrayBuffer, true);
  for (const d of [{ initial: 65537 }, { initial: 2, maximum: 1 }, { initial: 1, maximum: 65537 }]) throws(() => new Memory(d), RangeError);
  eq(new Memory({ initial: '1' }).buffer.byteLength, 65536);
  eq(new Memory({ initial: 0 }).buffer.byteLength, 0);
  eq(new Memory({ initial: 1, maximum: 65536 }).grow(1), 1);
  for (const d of [undefined, {}, { element: 'anyfunc' }, { element: 'i32', initial: 1 }, { element: 'anyfunc', initial: -1 }]) throws(() => new Table(d), TypeError);
  for (const d of [{ element: 'anyfunc', initial: 2, maximum: 1 }, { element: 'anyfunc', initial: 10000001 }]) throws(() => new Table(d), RangeError);
  eq(new Table({ element: 'externref', initial: 1 }).get(0), undefined);
  eq(new Table({ element: 'externref', initial: 1 }, 'v').get(0), 'v');
  eq(new Table({ element: 'anyfunc', initial: 1 }).get(0), null);
  throws(() => new Table({ element: 'anyfunc', initial: 1 }, 5), TypeError);
  for (const d of [undefined, {}, { value: 'i31' }]) throws(() => new Global(d), TypeError);
  same(['i32', 'i64', 'f32', 'f64', 'externref', 'anyfunc'].map(value => new Global({ value }).value), [0, 0n, 0, 0, undefined, null]);
  eq(new Global({ value: 'i32' }, 2 ** 32 + 5).value, 5);
  throws(() => new Global({ value: 'i64' }, 5), TypeError);
  for (const [C, k] of [[Memory, 'buffer'], [Table, 'length'], [Global, 'value'], [Instance, 'exports']])
    throws(() => Object.getOwnPropertyDescriptor(C.prototype, k).get.call({}), TypeError);
  throws(() => Memory.prototype.grow.call({}, 1), TypeError);
  class M2 extends Memory { twice() { return this.buffer.byteLength * 2; } }
  eq(new M2({ initial: 1 }).twice(), 131072);
}

// promises
{
  const m = new Mod(), f = m.importFunc('e', 'f', [], [I32]);
  m.func([I32], [I32], [], [get(0), call(f), O.i32_add], 'add');
  const bytes = m.bytes(), imports = { e: { f: () => 5 } }, log = [];
  const fails = async (p, E, text = '') => {
    ok(p instanceof Promise);
    try { await p; } catch (e) { ok(e instanceof E, `${e} is no ${E.name}`); ok(e.message.includes(text), e.message); return; }
    throw new Error(`no ${E.name}`);
  };
  const late = W.compile(bytes).then(x => { log.push('compiled'); return x; });
  log.push('after');
  const copy = bytes.slice(), mod = await late;
  same(log, ['after', 'compiled']);
  ok(mod instanceof Module);
  const r = await W.instantiate(bytes, imports);
  same(Object.keys(r), ['module', 'instance']);
  eq(r.instance.exports.add(1), 6);
  ok(r.module instanceof Module);
  const i = await W.instantiate(mod, imports);
  ok(i instanceof Instance);
  eq(i.exports.add(2), 7);
  const p = W.instantiate(copy, imports);
  copy.fill(0);
  eq((await p).instance.exports.add(3), 8, 'the bytes were copied');
  await fails(W.compile(new Uint8Array(4)), CompileError);
  await fails(W.compile(), TypeError);
  await fails(W.instantiate(bytes), TypeError);
  await fails(W.instantiate(bytes, 5), TypeError);
  await fails(W.instantiate(bytes, { e: {} }), LinkError);
  await fails(W.instantiate(mod, { e: { f: 1 } }), LinkError);
  await fails(W.instantiate(new Uint8Array(3), imports), CompileError);
  const s = new Mod();
  s.start(s.func([], [], [], [O.unreachable]));
  await fails(W.instantiate(s.bytes()), RuntimeError, 'unreachable');

  // responses, if the host has them
  const had = Object.getOwnPropertyDescriptor(globalThis, 'Response');
  if (!had) {
    eq(W.compileStreaming, undefined);
    class Response {
      constructor(b, type = 'application/wasm', good = true) { this.b = b; this.ok = good; this.headers = { get: () => type }; }
      async arrayBuffer() { return this.b.slice().buffer; }
    }
    globalThis.Response = Response;
    ok(W.compileStreaming === W.compileStreaming);
    ok(await W.compileStreaming(new Response(bytes)) instanceof Module);
    eq((await W.instantiateStreaming(Promise.resolve(new Response(bytes)), imports)).instance.exports.add(1), 6);
    ok(await W.compileStreaming(new Response(bytes, ' Application/WASM ')) instanceof Module);
    await fails(W.compileStreaming(new Response(bytes, 'text/html')), TypeError);
    await fails(W.compileStreaming(new Response(bytes, 'application/wasm', false)), TypeError);
    await fails(W.compileStreaming(5), TypeError);
    await fails(W.instantiateStreaming(new Response(bytes), {}), TypeError);
    await fails(W.instantiateStreaming(Promise.reject(new RangeError('net')), imports), RangeError, 'net');
    delete globalThis.Response;
  }
}
// a buffer without bytes, or that has lost them, is no module; it is no wrong argument
{
  const gone = () => { const b = new Uint8Array(empty).slice().buffer; b.transfer(); return b; };
  const view = Type => { const b = new Uint8Array(empty).slice().buffer, v = new Type(b); b.transfer(); return v; };
  for (const make of [() => new ArrayBuffer(0), () => new Uint8Array(0), gone, () => view(Uint8Array), () => view(DataView)]) {
    eq(W.validate(make()), false);
    throws(() => new Module(make()), CompileError);
    let e;
    await W.compile(make()).catch(x => { e = x; });
    ok(e instanceof CompileError);
  }
}

// the imports of a module are read before `instantiate` returns, those of bytes later
{
  const m = new Mod();
  m.importFunc('m', 'f', [], []);
  const seen = [], imports = { get m() { seen.push('m'); return { get f() { seen.push('f'); return () => {}; } }; } };
  const p = W.instantiate(new Module(m.bytes()), imports);
  same(seen, ['m', 'f']);
  ok(await p instanceof Instance);
  const q = W.instantiate(m.bytes(), imports);
  eq(seen.length, 2);
  await q;
  eq(seen.length, 4);
  const r = W.instantiate(new Module(m.bytes()), { get m() { throw new RangeError('no'); } });
  let e;
  await r.catch(x => { e = x; });
  ok(e instanceof RangeError);
}

// names of types are whole strings
throws(() => new Global({ value: 'i32\0' }), TypeError);
throws(() => new Global({ value: 'v128' }), TypeError);
throws(() => new Table({ element: 'i32', initial: 1 }), TypeError);
throws(() => new Table({ element: 'externref\0', initial: 1 }), TypeError);

done('api');
