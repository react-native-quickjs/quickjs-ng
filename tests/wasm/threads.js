// Several threads with one shared memory: they count, exchange, wait and wake, and make it grow under each other.
import * as os from "qjs:os";
import { Mod, I32, I64, SHARED, WIDE, i32, i64, get, set, tee, atomic, fence, sizeOf, growOf, O, loop, block, br, brIf } from './asm.js';
import { eq, ok, done } from './lib.js';

const PAGE = 65536, N = 4;
const kinds = [[I32, 4], [I64, 8], [I32, 1], [I32, 2], [I64, 1], [I64, 2], [I64, 4]];

function program(how) {
  const m = new Mod(), A = how & WIDE ? I64 : I32, a = x => (A === I64 ? i64(x) : i32(x));
  m.importMemory('m', 'memory', 1, 200, how);
  const times = (...code) => loop(undefined, code, get(0), i32(1), O.i32_sub, tee(0), brIf(0));
  // n times: add 3 and subtract 2, by every way there is
  kinds.forEach(([t], k) => {
    const c = t === I64 ? i64 : i32, at = a(64 + 8 * k), eqz = t === I64 ? O.i64_ne : O.i32_ne;
    m.func([I32], [], [], times(at, c(3), atomic(0x1e + k), O.drop, at, c(2), atomic(0x25 + k), O.drop), `add${k}`);
    // compare and exchange until it was us
    m.func([I32], [], [t, t], times(
      at, atomic(0x10 + k), set(1),
      loop(undefined, at, get(1), get(1), c(1), t === I64 ? O.i64_add : O.i32_add, atomic(0x48 + k), tee(2), get(1), eqz, get(2), set(1), brIf(0))), `cas${k}`);
  });
  // a lock: 0 free, 1 taken, 2 taken and somebody waits. What it guards is a plain number.
  const lock = a(8), count = a(16);
  m.func([I32], [], [I32], times(
    block(undefined,
      lock, i32(0), i32(1), atomic(0x48), tee(1), O.i32_eqz, brIf(0),
      loop(undefined,
        lock, i32(1), i32(2), atomic(0x48), O.drop,
        lock, i32(2), i64(-1), atomic(1), O.drop,
        lock, i32(0), i32(2), atomic(0x48), tee(1), brIf(0))),
    count, count, O.i32_load(), i32(1), O.i32_add, O.i32_store(),
    lock, i32(1), atomic(0x25), i32(1), O.i32_ne, [0x04, 0x40, lock, i32(0), atomic(0x17), lock, i32(1), atomic(0), O.drop, 0x0b]), 'locked');
  // one thread stores the data and then the flag, the other one waits for the flag in a loop
  m.func([I32], [], [], times(a(128), get(0), O.i32_store(), a(192), get(0), atomic(0x17), loop(undefined, a(192), atomic(0x10), brIf(0))), 'give');
  m.func([I32], [I32], [I32], [times(loop(undefined, a(192), atomic(0x10), get(0), O.i32_ne, brIf(0)),
    get(1), a(128), O.i32_load(), get(0), O.i32_ne, O.i32_add, set(1), a(192), i32(0), atomic(0x17)), get(1)], 'take');
  // Two orders of memory that a processor does not keep by itself. n times: write a number and then the flag, without waiting for anybody; and read
  // the flag and then the number, which must not be older. The result says how often it was.
  const up = [get(1), i32(1), O.i32_add, tee(1)], FAR = 0x100000;
  m.func([I32], [], [I32], times(up, O.drop, a(FAR), get(1), O.i32_store(), a(FAR + 4096), get(1), atomic(0x17)), 'publish');
  m.func([I32], [I32], [I32, I32], [times(a(FAR + 4096), atomic(0x10), set(1), a(FAR), O.i32_load(), get(1), O.i32_lt_u, get(2), O.i32_add, set(2)), get(2)], 'observe');
  // n times, together with another thread: set the own mark of this turn, then look at the other's. One of the two has to see a mark.
  const wide = A === I64 ? O.i64_extend_i32_u : O.nop, mark = who => [get(who), get(0), i32(6), O.i32_shl, O.i32_add, wide];
  m.func([I32, I32, I32], [], [I32], times(
    a(200), i32(1), atomic(0x1e), O.drop,
    get(3), i32(2), O.i32_add, set(3), loop(undefined, a(200), atomic(0x10), get(3), O.i32_lt_u, brIf(0)),
    mark(1), i32(1), atomic(0x17), mark(1), mark(2), atomic(0x10), O.i32_store(4)), 'cross');
  m.func([I32, I64], [I32], [], [a(32), get(0), get(1), atomic(1)], 'wait32');
  m.func([I64, I64], [I32], [], [a(40), get(0), get(1), atomic(2)], 'wait64');
  m.func([I32], [I32], [], [a(32), get(0), atomic(0)], 'notify32');
  m.func([I32], [I32], [], [a(40), get(0), atomic(0)], 'notify64');
  // n turns with another thread: wait until the flag has the own number, then give it the other's and wake once. The result: waits that nobody ended
  m.func([I32, I32, I32], [I32], [I32], [times(
    block(undefined, loop(undefined, a(48), atomic(0x10), get(1), O.i32_eq, brIf(1),
      a(48), get(2), i64(5000000000), atomic(1), i32(2), O.i32_eq, get(3), O.i32_add, set(3), br(0))),
    a(48), get(2), atomic(0x17), a(48), i32(1), atomic(0), O.drop), get(3)], 'pass');
  // waits in compiled code until the memory is that large, without anything but the size and loads
  m.func([I32], [A], [], [a(200), i32(1), atomic(0x1e), O.drop, loop(undefined, sizeOf(0), a(0), A === I64 ? O.i64_add : O.i32_add, get(0), A === I64 ? O.i64_extend_i32_u : O.nop, A === I64 ? O.i64_lt_u : O.i32_lt_u, brIf(0)),
    get(0), i32(PAGE), O.i32_mul, i32(4), O.i32_sub, A === I64 ? O.i64_extend_i32_u : O.nop, O.i32_load(), O.drop, sizeOf(0)], 'until');
  m.func([I32], [], [], times(a(1), growOf(0), O.drop), 'grow');
  m.func([I32], [I32], [], [get(0), A === I64 ? O.i64_extend_i32_u : O.nop, O.i32_load()], 'load');
  return m.bytes();
}

const file = import.meta.url.replace(/^file:\/\//, '').replace(/[^/]*$/, 'fixture_threads.js');
const workers = Array.from({ length: N }, () => {
  const w = { port: new os.Worker(file), got: [], want: [] };
  w.port.onmessage = ({ data }) => (w.want.length ? w.want.shift()(data) : w.got.push(data));
  return w;
});
const next = w => new Promise(r => (w.got.length ? r(w.got.shift()) : w.want.push(r)));
const start = (w, f, ...args) => (w.port.postMessage({ f, args }), next(w));
const result = async p => { const { r, error } = await p; eq(error, undefined, 'error'); return r; };
const all = (f, ...args) => Promise.all(workers.map(w => result(start(w, f, ...args))));

for (const how of [SHARED, SHARED | WIDE]) {
  const n = how & WIDE ? BigInt : Number;
  const memory = new WebAssembly.Memory(how & WIDE ? { initial: 1n, maximum: 200n, shared: true, address: 'i64' } : { initial: 1, maximum: 200, shared: true });
  const bytes = program(how), i32s = new Int32Array(memory.buffer), view = new DataView(memory.buffer);
  const me = new WebAssembly.Instance(new WebAssembly.Module(bytes), { m: { memory } }).exports;
  for (const w of workers) {
    // the module as its bytes, or itself
    w.port.postMessage({ program: w === workers[0] ? bytes : new WebAssembly.Module(bytes), memory, buffer: memory.buffer });
    eq((await next(w)).ready, true, 'the memory arrived');
  }
  for (let k = 0; k < kinds.length; k++) {
    const bits = 8 * kinds[k][1], at = 64 + 8 * k;
    for (const f of ['add', 'cas']) {
      view.setBigInt64(at, 0n, true);
      await all(`${f}${k}`, 5000);
      eq(view.getBigUint64(at, true), BigInt.asUintN(bits, BigInt(N * 5000)), `${f} ${k}`);
    }
  }
  await all('locked', 3000);
  eq(i32s[4], 3000 * N, 'what the lock guards');
  eq(i32s[2], 0, 'the lock');
  {
    const a = start(workers[0], 'give', 2000), b = start(workers[1], 'take', 2000);
    await result(a);
    eq(await result(b), 0, 'the data are there before the flag');
  }

  // who notifies sees whoever waits already, or that one sees the value
  Atomics.store(i32s, 12, 1);
  for (const p of [start(workers[0], 'pass', 20000, 1, 2), start(workers[1], 'pass', 20000, 2, 1)]) eq(await result(p), 0, 'wakes that were lost');
  // waiting: another value, no time, and woken by the program's instruction or by Atomics, on either side
  i32s[8] = 0;
  eq(await result(start(workers[0], 'wait32', 1, -1n)), 1);
  eq(await result(start(workers[0], 'wait64', 1n, -1n)), 1);
  eq(await result(start(workers[0], 'wait32', 0, 1000000n)), 2);
  eq(await result(start(workers[0], 'wait64', 0n, 0n)), 2);
  eq(me.notify32(5), 0);
  for (const [f, zero, index, wake] of [
    ['wait32', 0, 8, () => me.notify32(1)],
    ['wait32', 0, 8, () => Atomics.notify(i32s, 8, 1)],
    ['wait64', 0n, 10, () => me.notify64(1)],
    ['wait64', 0n, 10, () => Atomics.notify(new BigInt64Array(memory.buffer), 5, 1)],
  ]) {
    const waiting = workers.map(w => start(w, f, zero, -1n));
    let woken = 0, spins = 0;
    while (woken < N) {
      const k = wake();
      ok(k === 0 || k === 1, 'one at a time');
      woken += k;
      if (!k) await new Promise(r => os.setTimeout(r, 1));
      ok(++spins < 20000, 'everybody waits at last');
    }
    for (const p of waiting) eq(await result(p), 0, `${f} woken`);
    eq(wake(), 0);
  }

  // growing: all threads grow at once, others look on in compiled code; every page is counted once
  const old = memory.buffer;
  const looking = [start(workers[2], 'until', 41), start(workers[3], 'until', 41)];
  while (Atomics.load(i32s, 50) !== 2) await new Promise(r => os.setTimeout(r, 1));
  await Promise.all([result(start(workers[0], 'grow', 20)), result(start(workers[1], 'grow', 20))]);
  for (const p of looking) ok((await result(p)) >= n(41));
  eq(old.byteLength, PAGE, 'the old buffer');
  for (const s of await all('length')) eq(s, 41 * PAGE);
  eq(memory.buffer.byteLength, 41 * PAGE);
  await all('grow', 50);
  eq(memory.buffer.byteLength, 200 * PAGE, 'the maximum');
  eq(me.load(200 * PAGE - 4), 0);
  {
    const a = [start(workers[0], 'publish', 600000)], b = [start(workers[2], 'observe', 600000), start(workers[3], 'observe', 600000)];
    await Promise.all(a.map(result));
    for (const p of b) eq(await result(p), 0, 'a flag before its number');
  }
  {
    const T = 8000, x = 0x200000, y = 0x300000, all32 = new Int32Array(memory.buffer);
    i32s[50] = 0;
    await Promise.all([result(start(workers[0], 'cross', T, x, y)), result(start(workers[1], 'cross', T, y, x))]);
    let none = 0;
    for (let i = 1; i <= T; i++) none += !all32[(x + 64 * i + 4) >> 2] && !all32[(y + 64 * i + 4) >> 2];
    eq(none, 0, 'turns in which neither saw the other');
  }
  for (const w of workers) {
    eq((await start(w, 'load', 200 * PAGE - 4)).r, 0);
    ok(/out of bounds/.test((await start(w, 'load', 200 * PAGE - 3)).error));
  }
}

// one that is not shared cannot be sent
{
  let e;
  try {
    workers[0].port.postMessage(new WebAssembly.Memory({ initial: 1 }));
  } catch (x) {
    e = x;
  }
  ok(e instanceof TypeError);
}
for (const w of workers) {
  w.port.postMessage({ end: true });
  w.port.onmessage = null;
}
done('threads');
