// Random groups of function types: type-fuzz.js FIRST COUNT. Prints for each seed whether the types are valid, which type is part of which, and
// which calls through a table work; that is the same in every engine and for every way to run a function.
import { Mod, I32, FUNCREF, NOFUNC, i32, get, callInd, refFunc, refNull, nullOf, ref, refOrNull, O } from './asm.js';
import { random } from './lib.js';

const args = globalThis.scriptArgs !== undefined ? scriptArgs.slice(1) : process.argv.slice(2);
const first = +(args[0] ?? 1), count = +(args[1] ?? 100);

for (let seed = first; seed < first + count; seed++) {
  const rnd = random(seed), n = k => rnd() % k, pick = a => a[n(a.length)];
  // few shapes, so that equal ones are frequent; and often a group is one there was, moved
  const groups = [], all = [];
  const make = () => {
    const at = all.length, size = 1 + n(3);
    if (groups.length && n(3) === 0) {
      const g = pick(groups), to = i => (i >= g.at ? i - g.at + at : i);
      const move = t => (t.i === undefined ? t : { ...t, i: to(t.i) });
      return g.list.map(t => ({ ...t, params: t.params.map(move), results: t.results.map(move), sup: t.sup === undefined ? undefined : to(t.sup) }));
    }
    const type = lim => {
      const k = n(8);
      if (k < 5) return { i: n(lim + (n(40) === 0)), null: n(2) };
      return k === 5 ? { t: I32 } : k === 6 ? { t: FUNCREF } : { t: refOrNull(NOFUNC) };
    };
    return Array.from({ length: size }, (_, k) => {
      const lim = at + size;
      if (at + k > 0 && n(2)) {
        // like its supertype, with something changed that may be right
        const sup = n(at + k), s = all[sup] ?? undefined;
        if (s !== undefined) {
          const vary = t => (n(4) ? t : t.i !== undefined ? { ...t, null: n(2) } : type(lim));
          return { params: s.params.map(vary), results: s.results.map(vary), sup, open: n(5) > 0 };
        }
      }
      return { params: Array.from({ length: n(2) }, () => type(lim)), results: Array.from({ length: n(3) }, () => type(lim)), open: n(3) > 0 };
    });
  };
  const val = t => (t.i === undefined ? t.t : t.null ? refOrNull(t.i) : ref(t.i));
  const build = list => {
    const m = new Mod();
    for (const g of list) m.rec(g.list.map(t => ({ ...t, params: t.params.map(val), results: t.results.map(val) })));
    return m;
  };
  let bads = 0;
  while (groups.length < 5 && bads < 20) {
    const g = { at: all.length, list: make() };
    if (WebAssembly.validate(build([...groups, g]).bytes())) {
      groups.push(g);
      all.push(...g.list);
    } else {
      bads++;
    }
  }
  const out = [bads, all.length];
  // which references are part of which
  for (let a = 0; a < all.length; a++) {
    let row = '';
    for (let b = 0; b < all.length; b++) {
      const m = build(groups);
      m.func([ref(a)], [ref(b)], [], get(0));
      row += +WebAssembly.validate(m.bytes());
    }
    out.push(row);
  }
  // a function of each type in a table, called as each type; what counts is only if it is called
  const m = build(groups);
  m.table(FUNCREF, all.length);
  all.forEach((t, i) => m.funcOf(i, [], O.unreachable));
  m.elem(i32(0), all.map((_, i) => i));
  const arg = t => (t.i !== undefined ? (t.null ? nullOf(t.i) : refFunc(t.i)) : t.t === I32 ? i32(1) : t.t === FUNCREF ? refNull(FUNCREF) : refNull(NOFUNC));
  all.forEach((t, i) => m.func([I32], [I32], [], [t.params.map(arg), get(0), callInd(i), t.results.map(() => O.drop), i32(1)], `c${i}`));
  let e;
  try { e = m.make(); } catch (x) { out.push('no module'); }
  if (e !== undefined)
    for (let i = 0; i < all.length; i++) {
      let row = '';
      for (let k = 0; k < all.length; k++)
        try { e[`c${i}`](k); } catch (x) { row += /unreachable/.test(x.message) ? 1 : 0; }
      out.push(row);
    }
  console.log(`${seed}: ${out.join(' ')}`);
}
