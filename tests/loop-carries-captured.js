/* A call that goes on from the simple program of a function in the optimized one takes with it the variables that closures have, and what a
   for-in or a switch around the loop has on the operand stack. */
import { assert } from "./assert.js";

const run = (src) => (0, eval)(src);
const long = 40000; /* more turns than a loop makes in the simple program */

function same(source, ...args) {
    const want = run(source + "//warm"), cold = run(source);
    let expected;
    for (let i = 0; i < 9; i++) /* optimized from its start at the end */
        expected = want(...args);
    assert(cold(...args), expected, source);
    return expected;
}

// closures made before the loop, in it and after it see one variable, and the arguments too
assert(same(`(function (n, a) {
  let c = 0, log = [];
  const inc = () => { c++; a += 2; }, get = () => c + "/" + a + "/" + n;
  for (let i = 0; i < n; i++) { inc(); c += 1; if (i % 9999 == 0) log.push(get()); }
  a++; c = c * 2;
  log.push(get(), (() => c)());
  return log.join();
})`, long, 5).endsWith("160000/80006/40000,160000"));

// a closure that outlives the call
const f = run(`(function (n) { let x = 0; const o = { get: () => x, set: (v) => { x = v; } }; while (x < n) x++; o.last = () => ++x; return o; })`)(long);
assert(f.get(), long);
f.set(7);
assert(f.last(), 8);
assert(f.get(), 8);

// the only closure is gone when the call moves; a variable of each turn is its own
same(`(function (n) {
  let x = { v: 1 }, t = 0, fs = [];
  (() => x)();
  for (let i = 0; i < n; i++) { let k = i; if (i % 8000 == 0) fs.push(() => k++ + i); t += x.v; }
  return t + fs.map((g) => g() + g()).join();
})`, long);

// a loop in for-in loops, whose enumerators are on the stack
same(`(function (n) {
  const o = { a: 1, b: 2, c: 3 }, p = { x: "u", y: "v" };
  let s = "", t = 0;
  const add = (v) => { t += v; };
  for (const k in o) {
    for (const j in p) {
      for (let i = 0; i < n; i++) add(o[k]);
      s += k + j + t + ";";
    }
    if (k == "a") delete o.b;
  }
  return s;
})`, long);

// the for-in loop itself is the long one
same(`(function (n) {
  const o = {};
  for (let i = 0; i < n; i++) o["k" + i] = i;
  let t = 0, last;
  for (const k in o) { t += o[k]; last = () => k; }
  return t + last();
})`, long);

// a loop in a switch, and one in a try, which stays
same(`(function (n) {
  let t = 0;
  switch (n % 7) { case 2: for (let i = 0; i < n; i++) t += i % 3; break; default: for (let i = 0; i < n; i++) t += i % 5; }
  try { for (let i = 0; i < n; i++) { t++; if (i == n - 1) throw t; } } catch (e) { t = e + 1; } finally { t *= 2; }
  for (const v of [1, 2]) for (let i = 0; i < n; i++) t += v;
  return t;
})`, long);

// an exception from the loop after the move, with the variables of closures
{
    let seen;
    const g = run(`(function (n, out) { let x = 0; out(() => x); for (const k in { a: 1 }) for (;;) if (++x == n) throw new RangeError(k + x); })`);
    let e;
    try { g(long, (h) => { seen = h; }); } catch (err) { e = err; }
    assert(e.message, "a" + long);
    assert(seen(), long);
}

// recursion in the loop, and calls of the function while its first call is still in it
same(`(function f(n, d) {
  let t = 0; const g = () => t;
  for (let i = 0; i < n; i++) { t += i & 3; if (d && i % 9000 == 0) t += f(n / 4, d - 1); }
  return g();
})`, long, 2);
