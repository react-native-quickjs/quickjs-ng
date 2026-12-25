// The official test suite, as converted by `wast2json` (or `wasm-tools json-from-wast`):
//
//   qjs --std tests/wasm/spec.js DIR/i32.json DIR/memory.json ...
//
// Commands about the text format are left out. What a file needs beyond the first version of WebAssembly shows up as failures of its modules.
import * as std from 'qjs:std';

const files = scriptArgs.slice(1);
let passed = 0, failed = 0, skipped = 0;

const spectest = () => ({
  print() {}, print_i32() {}, print_i64() {}, print_f32() {}, print_f64() {}, print_i32_f32() {}, print_f64_f64() {},
  global_i32: 666, global_i64: 666n, global_f32: 666.6, global_f64: 666.6,
  table: new WebAssembly.Table({ element: 'anyfunc', initial: 10, maximum: 20 }), memory: new WebAssembly.Memory({ initial: 1, maximum: 2 }),
});

const view = new DataView(new ArrayBuffer(8));
const externs = new Map();
const extern = n => { if (!externs.has(n)) externs.set(n, { extern: n }); return externs.get(n); };
function value(v) {
  switch (v.type) {
    case 'i32': return Number(v.value) | 0;
    case 'i64': return BigInt.asIntN(64, BigInt(v.value));
    case 'f32': view.setUint32(0, Number(v.value)); return view.getFloat32(0);
    case 'f64': view.setBigUint64(0, BigInt(v.value)); return view.getFloat64(0);
    case 'externref': return v.value === 'null' ? null : extern(v.value);
    case 'funcref': return null;
  }
  throw new Error(`a value of type ${v.type}`);
}
function matches(got, want) {
  if (want.type === 'f32' || want.type === 'f64') {
    // which NaN it is does not show in JavaScript
    if (String(want.value).startsWith('nan')) return got !== got;
    const w = value(want);
    return w !== w ? got !== got : Object.is(got, w);
  }
  if (want.type === 'funcref') return want.value === 'null' ? got === null : typeof got === 'function';
  if (want.type === 'externref' && want.value === undefined) return got !== null;
  return Object.is(got, value(want));
}

for (const file of files) {
  const dir = file.replace(/[^/]*$/, ''), named = new Map(), registry = { spectest: spectest() };
  const json = JSON.parse(std.loadFile(file));
  let last;
  const load = name => std.loadFile(dir + name, { binary: true });
  const make = name => new WebAssembly.Instance(new WebAssembly.Module(load(name)), registry).exports;
  const act = a => {
    const e = a.module === undefined ? last : named.get(a.module);
    if (a.type === 'get') return e[a.field].value;
    return e[a.field](...a.args.map(value));
  };
  const wants = (c, f, E, what) => {
    try { f(); } catch (e) {
      if (E.some(x => e instanceof x)) return;
      throw new Error(`${what}: ${e}, wanted "${c.text}"`);
    }
    throw new Error(`${what}: no error, wanted "${c.text}"`);
  };
  const { CompileError, LinkError, RuntimeError } = WebAssembly;
  for (const c of json.commands) {
    try {
      switch (c.type) {
        case 'module':
          last = undefined;
          last = make(c.filename);
          if (c.name !== undefined) named.set(c.name, last);
          break;
        case 'register': registry[c.as] = c.name === undefined ? last : named.get(c.name); break;
        case 'action': act(c.action); break;
        case 'assert_return': {
          const r = act(c.action), got = c.expected.length > 1 ? r : c.expected.length === 1 ? [r] : [];
          c.expected.forEach((w, i) => {
            const any = w.type === 'either' ? w.values : [w];
            if (!any.some(x => matches(got[i], x))) throw new Error(`${c.action.field}: ${String(got[i])}, wanted ${JSON.stringify(w)}`);
          });
          break;
        }
        case 'assert_trap': wants(c, () => act(c.action), [RuntimeError], c.action.field); break;
        case 'assert_exhaustion': wants(c, () => act(c.action), [RangeError], c.action.field); break;
        case 'assert_invalid': case 'assert_malformed':
          if (c.module_type === 'text') { skipped++; continue; }
          wants(c, () => new WebAssembly.Module(load(c.filename)), [CompileError], c.filename);
          break;
        case 'assert_unlinkable': wants(c, () => make(c.filename), [LinkError, TypeError], c.filename); break;
        case 'assert_uninstantiable': wants(c, () => make(c.filename), [RuntimeError, RangeError], c.filename); break;
        default: skipped++; continue;
      }
      passed++;
    } catch (e) {
      failed++;
      if (failed <= 200) console.log(`${file}:${c.line}: ${c.type}: ${e}`);
    }
  }
}
console.log(`${passed} passed, ${failed} failed, ${skipped} left out`);
if (failed) std.exit(1);
