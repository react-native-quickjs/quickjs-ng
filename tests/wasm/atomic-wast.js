// The official test of the atomic operations, test/core/threads/atomic.wast of WebAssembly/threads, read as text:
//
//   qjs --std tests/wasm/atomic-wast.js FILE [ROUNDS]
//
// Only the forms that file has are understood; anything else is an error. With ROUNDS every function is called so many times with addresses out
// of the memory first, which changes nothing but makes the engine compile it. All of it runs on a second thread: the first one may not wait.
import * as std from 'qjs:std';
import * as os from 'qjs:os';
import { Mod, I32, I64, SHARED, i32, i64, get, atomic, fence, O } from './asm.js';

const parent = os.Worker.parent;
if (parent) {
  parent.onmessage = ({ data }) => {
    parent.onmessage = null;
    let r;
    try { r = run(data.source, data.rounds); } catch (e) { r = { text: `${e}\n${e.stack}`, failed: 1 }; }
    parent.postMessage(r);
  };
} else {
  const source = std.loadFile(scriptArgs[1]), w = new os.Worker('./atomic-wast.js');
  if (source === null) throw new Error(`cannot read ${scriptArgs[1]}`);
  w.onmessage = ({ data }) => {
    print(data.text);
    std.exit(data.failed ? 1 : 0);
  };
  w.postMessage({ source, rounds: +(scriptArgs[2] || 0) });
}

function run(source, rounds) {
  const all = [], open = [all];
  for (const [t] of source.matchAll(/;;.*|"[^"]*"|[()]|[^\s()";]+/g)) {
    if (t.startsWith(';;')) continue;
    if (t === '(') { const l = []; open.at(-1).push(l); open.push(l); }
    else if (t === ')') open.pop();
    else open.at(-1).push(t);
  }
  if (open.length !== 1) throw new Error('the parentheses do not match');

  const ops = new Map([['memory.atomic.notify', 0], ['memory.atomic.wait32', 1], ['memory.atomic.wait64', 2]]);
  const widths = ['i32', 'i64', 'i328', 'i3216', 'i648', 'i6416', 'i6432'];
  const name = (w, op, rmw) => {
    const t = widths[w].slice(0, 3), bits = widths[w].slice(3), u = bits && op !== 'store' ? '_u' : '';
    return rmw ? `${t}.atomic.rmw${bits}.${op}${u}` : `${t}.atomic.${op}${bits}${u}`;
  };
  for (let w = 0; w < 7; w++) {
    ops.set(name(w, 'load'), 0x10 + w).set(name(w, 'store'), 0x17 + w);
    ['add', 'sub', 'and', 'or', 'xor', 'xchg', 'cmpxchg'].forEach((op, k) => ops.set(name(w, op, true), 0x1e + 7 * k + w));
  }
  const unknown = x => { throw new Error(`not understood: ${JSON.stringify(x)}`); };
  const types = { i32: I32, i64: I64 }, text = s => s.slice(1, -1);

  function code(x, names) {
    const [op, ...rest] = x;
    if (op === 'i32.const') return i32(Number(rest[0]) | 0);
    if (op === 'i64.const') return i64(BigInt.asIntN(64, BigInt(rest[0])));
    if (op === 'local.get') return get(names.has(rest[0]) ? names.get(rest[0]) : Number(rest[0]));
    if (op === 'drop') return [code(rest[0], names), O.drop];
    if (op === 'atomic.fence') return fence;
    if (op === 'i64.store') return [rest.map(a => code(a, names)), O.i64_store()];
    if (!ops.has(op)) unknown(x);
    const n = ops.get(op), align = typeof rest[0] === 'string' ? rest.shift().match(/^align=(\d+)$/) : null;
    return [rest.map(a => code(a, names)), align ? atomic(n, 0, 0, Math.log2(+align[1])) : atomic(n)];
  }

  function moduleOf(x) {
    const m = new Mod();
    for (const part of x.slice(1)) {
      if (part[0] === 'memory') {
        const shared = part.at(-1) === 'shared', [min, max] = part.slice(1).filter(v => v !== 'shared').map(Number);
        m.memory(min, max, undefined, shared ? SHARED : 0);
      } else if (part[0] === 'func') {
        const names = new Map(), params = [], results = [], body = [];
        let as;
        for (const p of part.slice(1)) {
          if (p[0] === 'export') as = text(p[1]);
          else if (p[0] === 'param') { names.set(p[1], params.length); params.push(types[p[2]]); }
          else if (p[0] === 'result') results.push(types[p[1]]);
          else body.push(code(p, names));
        }
        m.func(params, results, [], body, as);
      } else unknown(part);
    }
    return m.bytes();
  }

  const value = ([t, v]) => (t === 'i32.const' ? Number(v) | 0 : t === 'i64.const' ? BigInt.asIntN(64, BigInt(v)) : unknown(t));
  const count = {}, bad = [];
  let last;
  const invoke = x => (x[0] === 'invoke' ? last[text(x[1])](...x.slice(2).map(value)) : unknown(x));
  const heat = x => {
    const f = last[text(x[1])], args = x.slice(2).map(value);
    if (typeof args[0] !== 'number') return;
    args[0] = -8;                                         // aligned, and behind any memory
    for (let i = 0; i < rounds; i++) try { f(...args); throw new Error('no trap'); } catch (e) { if (!(e instanceof WebAssembly.RuntimeError)) throw e; }
  };
  const hot = new Set();

  for (const c of all) {
    count[c[0]] = (count[c[0]] || 0) + 1;
    try {
      if (c[0] === 'module') last = new WebAssembly.Instance(new WebAssembly.Module(moduleOf(c))).exports;
      else {
        const call = c[0] === 'invoke' ? c : c[1];
        if (rounds && call[0] === 'invoke' && !hot.has(last[text(call[1])])) { hot.add(last[text(call[1])]); heat(call); }
        if (c[0] === 'invoke') invoke(c);
        else if (c[0] === 'assert_return') {
          const got = invoke(c[1]), want = c[2] === undefined ? undefined : value(c[2]);
          if (!Object.is(got, want)) throw new Error(`${got}, not ${want}`);
        } else if (c[0] === 'assert_trap') {
          let e;
          try { invoke(c[1]); } catch (x) { e = x; }
          if (!(e instanceof WebAssembly.RuntimeError)) throw new Error(`${e}, not a trap`);
          const want = { 'out of bounds memory access': /bounds/, 'unaligned atomic': /align/, 'expected shared memory': /shared/ }[text(c[2])] || unknown(c[2]);
          if (!want.test(e.message)) throw new Error(`"${e.message}" for ${c[2]}`);
        } else if (c[0] === 'assert_invalid') {
          const bytes = new Uint8Array(moduleOf(c[1]));
          let e;
          try { new WebAssembly.Module(bytes); } catch (x) { e = x; }
          if (!(e instanceof WebAssembly.CompileError)) throw new Error(`${e}, not a CompileError`);
          const want = { 'unknown memory': /memory/, 'atomic alignment must be natural': /align/ }[text(c[2])] || unknown(c[2]);
          if (!want.test(e.message)) throw new Error(`"${e.message}" for ${c[2]}`);
        } else unknown(c);
      }
    } catch (e) {
      bad.push(`${JSON.stringify(c).slice(0, 150)}: ${e}`);
    }
  }
  return { text: [...bad, `${Object.entries(count).map(([k, n]) => `${k} ${n}`).join(', ')}: ${bad.length} failed`].join('\n'), failed: bad.length };
}
