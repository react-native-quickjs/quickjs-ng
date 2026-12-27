// Modules that have to be refused, with the reason, and that everything cut short or changed is answered without harm.
import { Mod, O, I32, I64, F32, F64, FUNCREF, EXTERNREF, i32, i64, f32, get, set, tee, gget, gset, call, callInd, br, brIf, brTable, block, loop, iff, memInit,
  memFill, memGrow, dataDrop, tget, tset, tabInit, tabCopy, refNull, refIsNull, refFunc, selectT, flat, u32, vec, str } from './asm.js';
import { eq, invalid, ok, done } from './lib.js';

const HEAD = [0, 0x61, 0x73, 0x6d, 1, 0, 0, 0];
const raw = (...parts) => new Uint8Array(flat([HEAD, parts]));
const sec = (id, ...body) => { const b = flat(body); return [id, u32(b.length), b]; };
const MIS = 'type mismatch';
// a function with a body, in a module that has one of everything
const body = (params, results, locals, code, text, what) => {
  const m = new Mod();
  m.memory(1);
  m.table(FUNCREF, 1);
  m.table(EXTERNREF, 1);
  m.global(I32, false, i32(0));
  m.global(I64, true, i64(0));
  m.func([I32], [I64], [], [i64(1)]);
  m.func(params, results, locals, code, 'f');
  invalid(m, text, what);
};
const fine = (params, results, locals, code) => {
  const m = new Mod();
  m.func(params, results, locals, code, 'f');
  eq(WebAssembly.validate(m.bytes()), true);
};

body([], [I32], [], [], MIS, 'nothing on the stack at the end');
body([], [], [], [i32(1)], MIS, 'something left');
body([], [I32], [], [i64(1)], MIS);
body([], [I32], [], [i32(1), i32(1)], MIS);
body([], [I32], [], [i32(1), O.i32_add], MIS);
body([], [I32], [], [i32(1), i64(1), O.i32_add], MIS);
body([], [], [], [O.drop], MIS);
body([F32], [F64], [], [get(0)], MIS);
body([], [], [], [get(0), O.drop], 'unknown local');
body([I32], [], [I32], [i32(1), set(2)], 'unknown local');
body([I32], [], [], [i64(1), tee(0), O.drop], MIS);
body([], [], [], [i32(1), gset(0)], 'global is immutable');
body([], [], [], [i32(1), gset(1)], MIS);
body([], [], [], [gget(2), O.drop], 'unknown global');
body([], [], [], [call(9)], 'unknown function');
body([], [], [], [i64(1), call(0), O.drop], MIS);
body([], [], [], [i32(0), i32(0), callInd(0, 1), O.drop], 'needs a table of functions');
body([], [], [], [i32(0), i32(0), callInd(0, 5), O.drop], 'unknown table');
body([], [], [], [i32(0), i32(0), callInd(77), O.drop], 'unknown type');
body([], [], [], [br(1)], 'unknown label');
body([], [], [], [i32(0), brTable([0, 3], 0)], 'unknown label');
body([], [I32], [], [block(I32, block(undefined, i32(1), i32(0), brTable([0], 1)), i32(2))], 'labels of a br_table differ');
body([], [I32], [], [block(I32, i32(0), brIf(0))], MIS);
body([], [I32], [], [i32(1), iff(I32, i32(1))], 'needs an else');
body([], [I32], [], [i32(1), iff(I32, i32(1), i64(1))], MIS);
body([], [], [], [i32(1), O.else, O.end], 'else must follow an if');
body([], [I32], [], [i32(1), block(undefined, O.i32_eqz, O.drop), i32(0)], MIS, 'a block does not see what is under it');
body([], [], [], [loop(I32, br(0)), O.drop, i32(1)], MIS);
body([], [], [], [O.end], 'operators remaining');
body([], [], [], [i32(0), O.i32_load(0, 3), O.drop], 'alignment');
body([], [], [], [i32(0), i64(0), O.i32_store()], MIS);
body([], [], [], [memInit(0)], 'data count section required');
body([], [], [], [dataDrop(0)], 'data count section required');
body([], [], [], [i32(0), i32(0), i32(0), tabInit(0)], 'unknown elem segment');
body([], [], [], [i32(0), i32(0), i32(0), tabCopy(0, 1)], MIS);
body([], [], [], [i32(0), refNull(EXTERNREF), tset(0)], MIS);
body([], [], [], [i32(0), tget(7), O.drop], 'unknown table');
body([], [], [], [i32(0), refIsNull, O.drop], 'needs a reference');
body([], [], [], [refFunc(0), O.drop], 'undeclared function reference');
body([], [], [], [refNull(FUNCREF), refNull(FUNCREF), i32(0), O.select, O.drop], MIS);
body([], [], [], [i32(0), i32(0), i32(0), selectT(I64), O.drop], MIS);
body([], [], [], [i32(0), i64(0), i32(0), O.select, O.drop], MIS);
body([], [], [], [0x1c, 2, I32, I32], 'invalid result arity');
body([], [], [], [0xfd, 0x9a, 1], 'unknown opcode');
body([], [], [], [0xfe, 0], 'unexpected end');
body([], [], [], [0xfe, 0x4f], 'atomic');
body([], [], [], [0x12, 9], 'unknown function');
body([], [I32], [], [i32(0), 0x13, 0, 9], 'unknown table');
{
  const m = new Mod(), f = m.func([], [I64], [], [i64(0)]);
  m.func([], [I32], [], [0x12, f]);
  invalid(m, 'type mismatch');
}
body([], [], [], [0xff], 'unknown opcode');
body([], [], [], [0xfc, 99], 'unknown opcode');
body([], [], [], [0x41, 0x80, 0x80, 0x80, 0x80, 0x70, O.drop], 'integer too large');
body([], [], [], [0x41, 0x80, 0x80, 0x80, 0x80, 0x80, 0, O.drop], 'integer representation too long');
body([], [], [], [O.unreachable, i32(1), O.i64_eqz, O.drop], MIS, 'types count also where nobody comes');
body([], [], [], [O.unreachable, get(9), O.drop], 'unknown local');
fine([], [I32], [], [O.unreachable, O.select, O.i32_add]);
fine([], [], [], [O.unreachable, i64(1), O.i64_eqz, O.i32_add, O.drop]);
fine([], [I32], [], [block(I32, O.unreachable, br(0))]);
{
  const m = new Mod();
  for (const [code, text] of [[[i32(0), O.i32_load(), O.drop], 'unknown memory'], [[i32(0), memGrow, O.drop], 'unknown memory'],
    [[i32(0), i32(0), i32(0), memFill], 'unknown memory']]) {
    const n = new Mod();
    n.func([], [], [], code);
    invalid(n, text);
  }
  m.importFunc('a', 'b', [], []);
  m.func([], [I32], Array(50001).fill(I32), [i32(1)]);
  invalid(m, 'too many locals');
}

// around the functions
{
  const bad = (f, text) => { const m = new Mod(); f(m); invalid(m, text); };
  bad(m => { for (let i = 0; i <= 100; i++) m.memory(1); }, 'memories');
  bad(m => m.memory(65537), 'at most 65536 pages');
  bad(m => m.memory(2, 1), 'must not be greater than maximum');
  bad(m => m.table(FUNCREF, 2, 1), 'must not be greater than maximum');
  bad(m => m.table(I32, 1), 'reference type');
  bad(m => m.global(I32, false, i64(1)), MIS);
  bad(m => m.global(I32, false, []), MIS);
  bad(m => m.global(I32, false, [i32(1), i32(1)]), MIS);
  bad(m => m.global(I32, false, [i32(1), O.i32_eqz]), 'constant expression required');
  bad(m => m.global(I32, false, gget(0)), 'unknown global');
  bad(m => { m.global(I32, true, i32(1)); m.global(I32, false, gget(0)); }, 'constant expression required');
  bad(m => m.global(FUNCREF, false, refFunc(3)), 'unknown function');
  bad(m => m.export('x', 0, 0), 'unknown function');
  bad(m => m.export('x', 2, 0), 'unknown memory');
  bad(m => { m.memory(1); m.export('x', 2, 0).export('x', 2, 0); }, 'duplicate export name');
  bad(m => m.start(m.func([I32], [], [], [])), 'start function');
  bad(m => m.start(4), 'unknown function');
  bad(m => m.data(i32(0), [1]), 'unknown memory');
  bad(m => { m.memory(1); m.data(i64(0), [1]); }, MIS);
  bad(m => m.elem(i32(0), []), 'unknown table');
  bad(m => { m.table(FUNCREF, 1); m.elem(i32(0), [0]); }, 'unknown function');
  bad(m => { m.table(EXTERNREF, 1); m.elemExprs(FUNCREF, [refNull(FUNCREF)], 0, i32(0)); }, MIS);
  bad(m => { for (let i = 0; i < 101; i++) m.table(FUNCREF, 0); }, 'too many');
  bad(m => { m.types.push([0x60, 0, 1, 0x7a]); }, '');
  bad(m => { m.types.push([0x61, 0]); }, 'malformed function type');
}

// the container
invalid(new Uint8Array([]), 'magic header');
invalid(new Uint8Array([0, 0x61, 0x73]), 'magic header');
invalid(new Uint8Array([0, 0x61, 0x73, 0x6d]), 'binary version');
invalid(new Uint8Array([0, 0x61, 0x73, 0x6d, 2, 0, 0, 0]), 'binary version');
invalid(raw([14, 0]), 'malformed section id');
invalid(raw([1, 5, 0]), 'unexpected end');
invalid(raw(sec(1, 0, 0)), 'section size mismatch');
invalid(raw(sec(1, u32(1000000), 0)), '');
invalid(raw(sec(1, 0xff, 0xff, 0xff, 0xff, 0x0f)), '');
invalid(raw(sec(3, 0), sec(1, 0)), 'unexpected section');
invalid(raw(sec(1, 0), sec(1, 0)), 'unexpected section');
invalid(raw(sec(1, vec([[0x60, 0, 0]])), sec(3, 1, 0)), 'inconsistent lengths');
invalid(raw(sec(1, vec([[0x60, 0, 0]])), sec(3, 1, 0), sec(10, 0)), 'inconsistent lengths');
invalid(raw(sec(5, 1, 0, 1), sec(12, 1)), 'inconsistent lengths');
invalid(raw(sec(0, 5, 0x61)), 'unexpected end');
invalid(raw(sec(0, 2, 0xc0, 0x80)), 'UTF-8');
invalid(raw(sec(2, 1, str('a'), 1, 0xff, 0, 0)), 'UTF-8');
invalid(raw(sec(2, 1, str('a'), str('b'), 5, 0)), 'malformed import kind');
invalid(raw(sec(2, 1, str('a'), str('b'), 3, I32, 2)), 'malformed mutability');
new WebAssembly.Module(raw(sec(5, 1, 3, 1, 2)));
new WebAssembly.Module(raw(sec(5, 1, 7, 1, 2)));
invalid(raw(sec(5, 1, 2, 1)), 'maximum');
invalid(raw(sec(5, 1, 6, 1)), 'maximum');
invalid(raw(sec(5, 1, 8, 1)), 'limits flags');
invalid(raw(sec(5, 1, 4, 0x81, 0x80, 0x80, 0x80, 0x80, 0x80, 0x40)), 'pages');
invalid(raw(sec(5, 1, 5, 2, 1)), 'maximum');
invalid(raw(sec(1, vec([[0x60, 0, 0]])), sec(3, 1, 0), sec(10, 1, u32(7654322))), 'too large');
eq(WebAssembly.validate(raw(sec(0, str('x')), sec(1, 0), sec(0, str('x'), 1, 2), sec(3, 0))), true);
// a number may take more bytes than it needs
eq(WebAssembly.validate(raw([1, 0x85, 0x80, 0x00, 1, 0x60, 0x80, 0, 0])), true);

// every prefix of a module with a bit of everything, and every byte changed: an answer, whatever it is
{
  const m = new Mod();
  const h = m.importFunc('e', 'h', [I32], [I32]);
  m.memory(1, 2, 'mem');
  m.table(FUNCREF, 3, 5, 't');
  m.global(F32, true, f32(1), 'g');
  const seg = m.data(undefined, [1, 2, 3]);
  m.data(i32(5), [4, 5]);
  const f = m.func([I32, F64], [I32], [I64, I32], [block(undefined, loop(undefined, get(0), O.i32_eqz, brIf(1), get(0), i32(1), O.i32_sub, tee(0), call(h), set(3), br(0))),
    i32(0), i32(0), i32(3), memInit(seg), get(3), get(0), iff(I32, i32(1), [get(1), O.i32_trunc_sat_f64_s]), O.i32_add, i32(2), O.i32_load(4), O.i32_xor], 'f');
  m.elem(i32(0), [f, h]);
  m.custom('name', [0]);
  const b = m.bytes();
  eq(WebAssembly.validate(b), true);
  const imports = { e: { h: x => x } };
  let good = 0;
  const attempt = x => {
    let mod;
    try { mod = new WebAssembly.Module(x); } catch (e) { if (!(e instanceof WebAssembly.CompileError)) throw e; return; }
    good++;
    try { new WebAssembly.Instance(mod, imports); } catch (e) {
      if (!(e instanceof WebAssembly.LinkError || e instanceof WebAssembly.RuntimeError || e instanceof TypeError || e instanceof RangeError)) throw e;
    }
  };
  for (let n = 0; n < b.length; n++) attempt(b.slice(0, n));
  for (let i = 0; i < b.length; i++)
    for (const x of [1, 2, 0x40, 0x80, 0xff]) {
      const c = b.slice();
      c[i] ^= x;
      attempt(c);
    }
  ok(good > 0);
}
// what a block leaves has the type the block says, whatever is known about it inside
{
  const check = (yes, code, results = [I32]) => { const m = new Mod(); m.func([], results, [], code); eq(WebAssembly.validate(m.bytes()), yes, flat(code).join()); };
  check(false, loop(I64, O.unreachable));
  check(true, loop(I32, O.unreachable));
  check(false, loop(I64, O.unreachable, O.unreachable, O.unreachable, O.select));
  check(false, block(I64, O.unreachable));
  check(false, [loop(F32, O.unreachable), O.i32_eqz]);
  check(false, loop(FUNCREF, refNull(EXTERNREF)));
  // a reference to one function type, which is less when it leaves the block
  const FUNC = 0x70, first = [0xd2, 0];
  for (const kind of [block, loop]) {
    const m = new Mod();
    const f = m.func([], [], [], []);
    m.elemDeclared([f]);
    m.func([], [[0x64, 0]], [], first);
    m.func([], [[0x64, 0]], [], kind([0x64, 0], first));
    eq(WebAssembly.validate(m.bytes()), true);
    m.func([], [[0x64, 0]], [], kind(FUNC, first));
    eq(WebAssembly.validate(m.bytes()), false);
  }
}
done('invalid');
