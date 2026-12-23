/* A function above the size limits for waiting runs a simple program at its first call too, made while the source is compiled. Its result, its
   positions and what it can do do not depend on its size or on which program runs. */
import { assert } from "./assert.js";

const run = (src) => (0, eval)(src);
const pad = (n, s) => Array.from({ length: n }, (_, i) => s(i)).join("\n");
const text = (f) => { try { return JSON.stringify(f()); } catch (e) { return `${e.name} ${e.message} ` + e.stack.split("\n").filter((l) => l.includes("<input>")).map((l) => l.replace(/^.*?(\d+:\d+)\)$/, "$1")).join(" "); } };
/* the outcome of each of the first calls of a new function and of its later calls */
function same(source, ...args) {
    const f = run(source), want = text(() => f(...args));
    for (let i = 0; i < 3; i++)
        assert(text(() => f(...args)), want);
    return want;
}

const big = 1500;
const work = pad(big, (i) => `  if (x > ${i}) { t += x * ${i}; o.k${i % 50} = [t, "s${i}"]; }`);
const sum = (x) => { let t = 0; for (let i = 0; i < big; i++) if (x > i) t += x * i; return t; };

// called once, more than once, with many variables, constants and inner functions
assert(run(`(function (x) { let t = 0; const o = {};\n${work}\n  return t; })`)(7), sum(7));
assert(same(`(function (x) { let t = 0; const o = {};\n${work}\n  return [t, Object.keys(o).length, o.k3]; })`, 1200), JSON.stringify([sum(1200), 50, [sum(1154) / 1154 * 1200, "s1153"]]));
assert(same(`(function (x) {\n${pad(5000, (i) => `  var v${i} = x + ${i}, w${i} = "c${i}";`)}\n  return [v4999, w4999, v0]; })`, 1), '[5000,"c4999",1]');
assert(same(`(function (x) {\n${pad(5000, (i) => `  const f${i} = () => x + ${i} + f${i ? i - 1 : 0}.length;`)}\n  return [f4999(), f0(), f77.name]; })`, 1), '[5000,1,"f77"]');

// labels far into the program
assert(same(`(function (x) { let t = 0; const o = {};\n${work}\n  l: { if (x < 5) break l; t = -1; }\n  switch (x) { case 1: t++; case 3: t += 10; break; default: t--; }\n  return x ? t : 0; })`, 3), String(3 + 6 - 9 + sum(3) + 10));

// an error in the first call and in later ones, after the large part, in a callback, and caught
assert(same(`(function (x) { let t = 0; const o = {};\n${work}\n  return o.k0.a.b; })`, 3).replace(/^\S+ .*? (?=\d+:)/, ""), `${big + 2}:10`);
assert(same(`(function (x) { let t = 0; const o = {};\n${work}\n  try { [1].map(() => t.a.b); } catch (e) { return e.stack.match(/:(\\d+:\\d+)/)[1]; } })`, 3), `"${big + 2}:23"`);

// a generator, an async function, a class constructor, eval and arguments
assert(same(`(function (x) { const g = function* (x) { let t = 0; const o = {};\n${work}\n  yield t; const r = yield t + 1; yield r + t; }(x); return [g.next().value, g.next().value, g.next(100).value, g.next().done]; })`, 3), JSON.stringify([sum(3), sum(3) + 1, sum(3) + 100, true]));
const later = run(`(async function (x) { let t = 0; const o = {};\n${work}\n  await null; t += await 5; return t; })`);
assert(await later(3), sum(3) + 5);
assert(await later(4), sum(4) + 5);
assert(same(`(function (x) { class A { constructor(x) { let t = 0; const o = {};\n${work}\n  this.t = t; this.n = new.target.name; } } class B extends A { constructor(x) { super(x);\n  let t = 0; const o = {};\n${work}\n this.u = t; } } return new B(x); })`, 3), JSON.stringify({ t: sum(3), n: "B", u: sum(3) }));
assert(same(`(function (x) { let t = 0; const o = {};\n${work}\n  return [eval("t + x"), arguments.length, (arguments[0] = 9, x)]; })`, 3), JSON.stringify([sum(3) + 3, 1, 9]));

// it calls itself, through a property too
assert(same(`(function (x) { const p = { f(x) { let t = 0; const o = {};\n${work}\n  return x > 0 ? t + this.f(x - 1) : t; } }; return p.f(x); })`, 4), String(sum(4) + sum(3) + sum(2)));

// a loop that the call leaves the simple program in, one it does not, and one with a captured variable
const loop = (n, use) => `(function (x) { let t = 0, c = 0; const o = {};\n${work}\n  const s = {}; let u = "";
  for (let i = 0; i < ${n}; i++) { c = (c * 31 + i) % 1000003; if (i % 9999 == 5) u += i; s.last = i; }
  ${use}
  return [t, c, u, s]; })`;
for (const use of ["", "try { u += o.k0.length; } catch { u = 0; }", "o.f = () => c++; o.f();"]) {
    for (const n of [10, 2000, 200000]) {
        let c = 0, u = "";
        for (let i = 0; i < n; i++) { c = (c * 31 + i) % 1000003; if (i % 9999 == 5) u += i; }
        if (use.startsWith("try")) u += 2;
        if (use.startsWith("o.f")) c++;
        assert(same(loop(n, use), 3), JSON.stringify([sum(3), c, u, { last: n - 1 }]));
    }
}

// a source that cannot be compiled is refused when it is evaluated, not at the call
for (const bad of ["break;", "let x;", "return 1 +;"]) {
    let e;
    try { run(`(function (x) { let t = 0; const o = {};\n${work}\n  ${bad} })`); } catch (x) { e = x; }
    assert(e instanceof SyntaxError, true);
}
