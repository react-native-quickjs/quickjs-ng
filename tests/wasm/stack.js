// The frames of WebAssembly in `stack`: which functions, in which order, and the byte each one is at. With `list` they are written for a comparison
// with another engine.
import {
  Mod, O, I32, I64, F64, get, i32, i64, f64, iff, loop, brIf, call, callInd, rcall, tee, FUNCREF, memFill, memCopy, throwTag, tryTable, catchAll, block,
} from './asm.js';
import { eq, ok, done } from './lib.js';

const list = [...(globalThis.scriptArgs ?? globalThis.process?.argv ?? [])].includes('list');
// [number, byte] of each frame; a byte is undefined if the engine does not know it
const frames = e => String(e.stack).split('\n').map(l => /wasm-function\[(\d+)\](?::0x([0-9a-f]+))?/.exec(l)).filter(m => m)
  .map(m => [+m[1], m[2] && parseInt(m[2], 16)]);
const caught = f => { try { f(); } catch (e) { return e; } throw new Error('nothing was thrown'); };
Error.stackTraceLimit = 100;
const far = Array(100).fill(O.nop);     // a function this long is not put into the ones that call it

// `want`: of each frame the function, the first byte of its instruction, and whether that may be unknown. If it is, the functions that were put into
// the one that is named are not named either.
let bytes;
function check(fn, want, what) {
  // the later ones run compiled, when functions are
  for (const turn of [0, 1, 11]) {
    let e;
    for (let i = 0; i <= turn; i++) e = caught(fn);
    const got = frames(e);
    if (list) {
      if (turn === 0) console.log(`${what}: ${got.map(([f, at]) => `${f}:${at === undefined ? '?' : at.toString(16)}`).join(' ')}`);
      continue;
    }
    const from = want[0][2] && got.length && got[0][1] === undefined ? want.length - got.length : 0, names = want.slice(from);
    eq(got.map(f => f[0]).join(), names.map(f => f[0]).join(), `${what}: the functions, turn ${turn}`);
    got.forEach(([f, at], i) => {
      if (at === undefined) ok(i === 0 && want[0][2], `${what}: function ${f} has no byte`);
      else eq(bytes[at], names[i][1], `${what}: the instruction at ${at} of function ${f}`);
    });
  }
}

const LOAD = 0x28, CALL = 0x10, IND = 0x11, UNREACHABLE = 0x00;
for (const pad of [[], far]) {
  const m = new Mod(), long = pad.length ? 'called' : 'put in';
  const host = m.importFunc('', 'f', [], []);
  m.memory(1, 3, 'mem');
  m.table(FUNCREF, 4, 4, 'tab');
  m.elem(i32(2), [host]);
  const none = m.type([], []), one = m.type([I32], [I32]);
  const leaf = {
    unreachable: [[], O.unreachable, UNREACHABLE],
    load: [[], [i32(-4), O.i32_load(), O.drop], LOAD],
    'load of a parameter': [[], [get(0), i32(70000), O.i32_add, O.i32_load(), O.drop], LOAD],
    store: [[], [get(0), i32(16), O.i32_shl, i32(1), O.i32_store(65535)], 0x36],
    divide: [[], [i32(7), get(0), i32(9), O.i32_sub, O.i32_div_s, O.drop], 0x6d, true],
    'long divide': [[], [i64(7), get(0), i32(9), O.i32_sub, O.i64_extend_i32_s, O.i64_rem_u, O.drop], 0x82, true],
    truncate: [[], [f64(1e30), get(0), O.f64_convert_i32_s, O.f64_mul, O.i32_trunc_f64_s, O.drop], 0xaa, true],
    'null in a table': [[], [i32(3), callInd(none)], IND, true],
    'outside a table': [[], [get(0), callInd(none)], IND, true],
    'another type': [[], [i32(1), i32(0), callInd(one), O.drop], IND, true],
    fill: [[], [i32(65530), i32(1), i32(9), memFill], 0xfc],
    copy: [[], [i32(0), i32(65530), get(0), memCopy], 0xfc],
    host: [[], call(host), CALL],
    'a host in a table': [[], [i32(2), callInd(none)], IND],
    'in a loop': [[I32], loop(undefined, get(1), i32(1), O.i32_add, tee(1), i32(9), O.i32_lt_s, brIf(0), get(1), i32(65536), O.i32_mul, O.i32_load(), O.drop), LOAD],
  };
  const cases = [];
  for (const name in leaf) {
    const [locals, code, op, vague] = leaf[name];
    const a = m.func([I32], [], locals, [pad, code]);
    // twice around it, and once behind a call that comes back
    const b = m.func([I32], [], [], [pad, get(0), iff(undefined, [get(0), call(a)])]);
    const c = m.func([I32], [I32], [], [i32(0), call(b), i32(9), call(b), i32(1)], name);
    cases.push([name, [[a, op, vague], [b, CALL], [c, CALL]]]);
  }
  // calls that return for the function leave no frame of it
  const t1 = m.func([I32], [], [], [far, get(0), O.i32_eqz, iff(undefined, O.unreachable), O.unreachable]);
  const t2 = m.func([I32], [], [], [get(0), rcall(t1)]);
  const tail = m.func([], [], [], [far, i32(1), call(t2)], 'tail');
  // a recursion of 5
  const deep = m.func([I32], [], [], [pad, get(0), O.i32_eqz, iff(undefined, O.unreachable), get(0), i32(1), O.i32_sub, call(m.n[0])], 'deep');
  m.func([], [], [], [O.unreachable], 'q');
  bytes = m.bytes();
  const inst = new WebAssembly.Instance(new WebAssembly.Module(bytes), { '': { f() { throw new Error('from the host'); } } }).exports;
  inst.tab.set(1, inst.q);
  for (const [name, want] of cases) check(() => inst[name](), want, `${name}, ${long}`);
  check(() => inst.tail(), [[t1, UNREACHABLE], [tail, CALL]], `tail call, ${long}`);
  check(() => inst.deep(4), [[deep, UNREACHABLE], ...Array(4).fill([deep, CALL])], `recursion, ${long}`);
  // through JavaScript and back: the runs one behind the other
  let way = [];
  const again = new WebAssembly.Instance(new WebAssembly.Module(bytes), { '': { f() { const w = way.pop(); if (w) w(); else throw new Error('at the end'); } } }).exports;
  const own = cases.find(c => c[0] === 'host')[1];
  for (const depth of [1, 2, 3])
    check(() => { way = Array(depth).fill(() => again.host()); again.host(); }, Array(depth + 1).fill(own).flat(), `${depth} times through JavaScript, ${long}`);
  check(() => { way = [() => again.unreachable()]; again.host(); }, [...cases[0][1], ...own], `a trap behind JavaScript, ${long}`);
}

// what was caught leaves nothing behind
{
  const m = new Mod(), f = m.importFunc('', 'f', [], []), t = m.tag([]);
  const thrower = m.func([], [], [], [far, call(f), throwTag(t)]);
  const run = m.func([], [], [], [far, block(undefined, tryTable(undefined, [catchAll(0)], call(thrower))), call(f), O.unreachable], 'run');
  let n = 0;
  bytes = m.bytes();
  const e = new WebAssembly.Instance(new WebAssembly.Module(bytes), { '': { f() { if (n++ % 3 === 0) throw new Error('caught'); if (n % 3 === 0) return; } } }).exports;
  check(() => { n = 0; e.run(); }, [[run, UNREACHABLE]], 'behind one that was caught');
  check(() => { n = 1; e.run(); }, [[run, UNREACHABLE]], 'behind a tag that was caught');
}

// no room for another frame, and so maybe none to find the bytes either
{
  const m = new Mod();
  const run = m.func([I64, F64], [], [I64, I64, F64], [far, get(0), get(1), call(0)], 'run');
  bytes = m.bytes();
  const e = new WebAssembly.Instance(new WebAssembly.Module(bytes)).exports;
  for (let i = 0; i < 3; i++) {
    const got = frames(caught(() => e.run(1n, 2)));
    ok(got.length > 50, 'the frames of an overflow');
    got.slice(1).forEach(([f, at]) => { eq(f, run, 'the function'); if (at !== undefined) eq(bytes[at], CALL, 'its call'); });
  }
}

// CallSite
{
  const m = new Mod();
  m.func([], [], [], [O.unreachable], 'run');
  bytes = m.bytes();
  const e = new WebAssembly.Instance(new WebAssembly.Module(bytes)).exports, before = Error.prepareStackTrace;
  Error.prepareStackTrace = (_, sites) => sites[0];
  const s = caught(e.run).stack;
  Error.prepareStackTrace = before;
  if (s && typeof s === 'object') {
    ok(/^wasm:\/\/wasm\/[0-9a-f]{8}$/.test(s.getFileName()), 'the file');
    eq(s.getLineNumber(), 1, 'the line');
    eq(bytes[s.getColumnNumber() - 1], UNREACHABLE, 'the column');
    eq(s.isNative(), false, 'native');
    eq(s.getFunction(), 0, 'the function');
  }
}
if (!list) done('stack');
