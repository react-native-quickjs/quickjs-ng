// Random calls between the functions of three modules and JavaScript, plain ones, ones that return for their function, and ones an exception ends.
// Prints what comes out: the same however the functions run. chain-fuzz.js FIRST COUNT
import { Mod, O, I32, FUNCREF, i32, get, set, iff, callInd, rcallInd, call, throwTag, tryOld } from './asm.js';
import { random } from './lib.js';

const [first, count] = scriptArgs.slice(-2).map(Number), FNS = 12, P = [I32, I32];
for (let seed = first; seed < first + count; seed++) {
  const rand = random(seed * 7919 + 1), pick = n => rand() % n;
  const table = new WebAssembly.Table({ element: 'anyfunc', initial: FNS }), tag = new WebAssembly.Tag({ parameters: ['i32'] });
  let budget = 0;
  const host = (d, s) => {
    if (budget-- < 0 || d <= 0) return s;
    const f = table.get((s >>> 0) % FNS);
    if (s % 5 === 1) try { return f(d - 1, s ^ 5); } catch (e) { return e instanceof WebAssembly.Exception ? e.getArg(tag, 0) : -1; }
    return f(d - 1, s ^ 5);
  };
  for (let k = 0; k < 3; k++) {
    const m = new Mod(), t = m.type(P, [I32]), h = m.importFunc('e', 'h', P, [I32]), g = m.importTag('e', 'x', [I32]);
    m.importTable('e', 't', FUNCREF, FNS);
    const made = [];
    for (let i = 0; i < 4; i++) {
      const args = () => [get(0), i32(1), O.i32_sub, get(1), i32(pick(100)), O.i32_add];
      const one = () => (pick(4) === 0 ? [args(), call(h)] : [args(), i32(pick(FNS)), callInd(t)]);
      const safe = () => tryOld(I32, one(), [g, [i32(pick(50)), O.i32_add]]);
      const code = [get(0), i32(0), O.i32_le_s, iff(undefined, [get(1), i32(7), O.i32_and, i32(pick(8)), O.i32_eq, iff(undefined, [get(1), throwTag(g)]), get(1), i32(31), O.i32_mul, O.return])];
      for (let n = pick(3); n > 0; n--) code.push(pick(2) ? one() : safe(), get(1), O.i32_xor, set(1));
      code.push(pick(3) ? [args(), i32(pick(FNS)), pick(4) ? rcallInd(t) : callInd(t)] : one());
      made.push(m.func(P, [I32], [], code));
    }
    m.elem(i32(k * 4), made);
    m.make({ e: { h: host, x: tag, t: table } });
  }
  const out = [];
  for (let round = 0; round < 12; round++) {
    budget = 60;
    try {
      out.push(table.get(round % FNS)(3 + (round % 3), pick(1000)));
    } catch (e) {
      out.push(e instanceof WebAssembly.Exception ? `x${e.getArg(tag, 0)}` : String(e));
    }
  }
  console.log(`${seed}: ${out.join(' ')}`);
}
