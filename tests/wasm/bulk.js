// memory.fill, copy, init, data.drop, and what active segments do when an instance is made.
import { Mod, O, I32, FUNCREF, i32, get, memFill, memCopy, memInit, dataDrop, gget, callInd } from './asm.js';
import { eq, same, traps, throws, done } from './lib.js';

const OUT = 'memory access out of bounds', PAGE = 65536;
{
  const m = new Mod();
  m.memory(1, 2, 'mem');
  const seg = m.data(undefined, [1, 2, 3, 4, 5, 6, 7, 8]);
  m.data(i32(100), 'hello');
  for (const [n, op] of [['fill', memFill], ['copy', memCopy], ['init', memInit(seg)]]) m.func([I32, I32, I32], [], [], [get(0), get(1), get(2), op], n);
  m.func([], [], [], [dataDrop(seg)], 'drop');
  const e = m.make(), b = new Uint8Array(e.mem.buffer);
  same([...b.subarray(98, 107)], [0, 0, 104, 101, 108, 108, 111, 0, 0], 'an active segment');
  e.fill(10, 0x1ff, 5);
  same([...b.subarray(9, 16)], [0, 255, 255, 255, 255, 255, 0], 'memory.fill takes the low byte');
  e.init(20, 2, 4);
  same([...b.subarray(19, 25)], [0, 3, 4, 5, 6, 0], 'memory.init');
  e.copy(21, 20, 4);
  same([...b.subarray(20, 26)], [3, 3, 4, 5, 6, 0], 'memory.copy upwards');
  e.copy(20, 21, 4);
  same([...b.subarray(20, 26)], [3, 4, 5, 6, 6, 0], 'memory.copy downwards');
  e.fill(PAGE - 3, 9, 3);
  same([...b.subarray(PAGE - 4)], [0, 9, 9, 9]);
  for (const [f, args] of [['fill', [PAGE - 2, 1, 3]], ['fill', [-1, 1, 2]], ['fill', [PAGE + 1, 0, 0]], ['copy', [0, PAGE - 1, 2]], ['copy', [PAGE - 1, 0, 2]],
    ['copy', [PAGE + 1, 0, 0]], ['copy', [0, 1, -1]], ['init', [0, 6, 3]], ['init', [PAGE - 1, 0, 2]], ['init', [0, 9, 0]], ['init', [0, 1, -1]]])
    traps(() => e[f](...args), OUT, `${f} ${args}`);
  eq(b[PAGE - 2], 9, 'nothing was written');
  e.fill(PAGE, 0, 0);
  e.copy(PAGE, PAGE, 0);
  e.init(PAGE, 8, 0);
  e.drop();
  e.init(0, 0, 0);
  traps(() => e.init(0, 0, 1), OUT);
  e.drop();
}

// segments at a place a global says; the ones in front of one that does not fit are done
{
  const mem = new WebAssembly.Memory({ initial: 1 }), tab = new WebAssembly.Table({ element: 'anyfunc', initial: 4 });
  const build = at => {
    const m = new Mod();
    m.importMemory('e', 'mem', 1);
    m.importTable('e', 'tab', FUNCREF, 4);
    const g = m.importGlobal('e', 'at', I32, false);
    const f = m.func([], [I32], [], [i32(11)]);
    m.elem([gget(g), i32(1), O.i32_add], [f]);
    m.data([gget(g), i32(2), O.i32_mul], [7]);
    m.data(gget(g), [8]);
    m.data(i32(at), [9, 9]);
    return m.module();
  };
  new WebAssembly.Instance(build(200), { e: { mem, tab, at: 2 } });
  const b = new Uint8Array(mem.buffer);
  same([b[4], b[2], b[200], b[201]], [7, 8, 9, 9]);
  eq(tab.get(3)(), 11);
  b.fill(0);
  throws(() => new WebAssembly.Instance(build(PAGE - 1), { e: { mem, tab, at: 1 } }), WebAssembly.RuntimeError, 'data segment 2 is out of bounds');
  same([b[2], b[1], b[PAGE - 1]], [7, 8, 0], 'the segments in front are there');
  eq(tab.get(2)(), 11, 'and what is in the table goes on working');
  throws(() => new WebAssembly.Instance(build(0), { e: { mem, tab, at: 3 } }), WebAssembly.RuntimeError, 'table initializer 0 is out of bounds');
}

// a data segment of a module that says its number of segments, and none is passive
{
  const m = new Mod(), v = m.type([], [I32]);
  m.count = true;
  m.memory(1);
  m.data(i32(0), [42]);
  const f = m.func([], [I32], [], [i32(0), O.i32_load()]);
  m.table(FUNCREF, 1);
  m.elem(i32(0), [f]);
  m.func([], [I32], [], [i32(0), callInd(v)], 'f');
  eq(m.make().f(), 42);
}
done('bulk');
