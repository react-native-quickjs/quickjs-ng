// For linked.sh, with --std: `write DIR` writes modules, `run DIR` loads them and prints what they do.
import { Mod, I32, F64, FUNCREF, i32, f64, get, set, tee, loop, brIf, call, callInd, inMem, sizeOf, growOf, copyOf, throwTag, tryTable, catchTag, block } from './asm.js';

const [what, dir] = scriptArgs.slice(-2), ADD = 0x6a;

// what an instance has: memories, a table, globals, imports, helpers, exceptions, traps
function large() {
  const m = new Mod(), imp = m.importFunc('e', 'f', [I32], [I32]);
  m.memory(1, 3, 'mem');
  m.memory(1, 3, 'other');
  m.data(i32(16), 'several memories', 1);
  const t = m.type([I32], [I32]), tag = m.tag([I32]);
  m.table(FUNCREF, 2);
  const inc = m.func([I32], [I32], [], [get(0), i32(1), ADD]), dbl = m.func([I32], [I32], [], [get(0), get(0), ADD]);
  m.elem(i32(0), [inc, dbl]);
  m.func([I32, I32], [I32], [], [get(0), get(1), callInd(t)], 'indirect');
  m.func([I32], [I32], [], [get(0), call(imp), call(inc)], 'imported');
  m.func([], [I32], [], [i32(0), i32(16), i32(16), copyOf(0, 1), i32(3), inMem(0, 0x2d)], 'copy');
  m.func([I32], [I32], [], [get(0), growOf(1), sizeOf(0), ADD, sizeOf(1), ADD], 'grow');
  m.func([I32], [I32], [], [get(0), inMem(0, 0x28)], 'load0');
  m.func([I32], [I32], [], [get(0), inMem(1, 0x28)], 'load1');
  m.func([I32], [I32], [], [block(I32, tryTable(undefined, [catchTag(tag, 0)], get(0), throwTag(tag)), i32(-1))], 'caught');
  m.func([I32], [I32], [I32], [loop(undefined, get(1), get(0), ADD, set(1), get(0), i32(1), 0x6b, tee(0), brIf(0)), get(1)], 'sum');
  m.func([F64], [F64], [], [get(0), f64(0.5), 0xa2], 'half');
  return m;
}
const answer = n => { const m = new Mod(); m.func([], [I32], [], [i32(n)], 'answer'); return m; };

if (what === 'write') {
  for (const [name, m] of [['none', new Mod()], ['large', large()], ['one', answer(1)], ['two', answer(2)]]) std.writeFile(`${dir}/${name}.wasm`, new Uint8Array(m.bytes()).buffer);
} else {
  const load = name => new WebAssembly.Module(new Uint8Array(std.loadFile(`${dir}/${name}.wasm`, { binary: true }))), out = [];
  const e = new WebAssembly.Instance(load('large'), { e: { f: x => x * 3 } }).exports;
  const say = f => { try { out.push(f()); } catch (x) { out.push(`${x.constructor.name}: ${x.message}`); } };
  for (const f of [() => e.indirect(20, 0), () => e.indirect(20, 1), () => e.indirect(20, 2), () => e.imported(5), e.copy, () => e.grow(1), () => e.load0(65532),
    () => e.load0(65533), () => e.load1(131068), () => e.load1(131069), () => e.caught(9), () => e.sum(1000), () => e.half(3)]) say(f);
  console.log(out.join('\n'));
  console.log('answer', new WebAssembly.Instance(load('one')).exports.answer());
}
