/* A function with a loop starts in a simple program and goes on in an optimized one, at the head of the loop, when the loop is long. The call
   does and gives the same as one that runs the optimized program from its start: a function that ran before does that. */
import { assert } from "./assert.js";

const run = (src) => (0, eval)(src);
const long = 3000; /* more turns than a loop makes in the simple program */

function outcome(f, self, args) {
    try {
        const r = Reflect.apply(f, self, args());
        return typeof r === "object" && r ? JSON.stringify(r) : String(r) + typeof r;
    } catch (e) {
        /* the frames of the function and of what it called; the last ones are the callers here */
        return `${e.name} ${e.message} ${e.stack.split("\n").filter((l) => l.includes("<input>")).join("|")}`;
    }
}

/* `warm` are arguments that make the first call short */
function same(source, args, warm, self) {
    const cold = run(source), hot = run(source);
    outcome(hot, self, warm);
    const want = outcome(hot, self, args);
    for (let i = 0; i < 3; i++)
        assert(outcome(cold, self, args), want, source);
    return want;
}

const none = () => [0, () => 0, {}];

// strings, objects and functions that only a variable has, and that the loop replaces
same(`(function (n, make) {
  let s = "a", o = { k: 0 }, f = make(0), list = [], prev = null;
  for (let i = 0; i < n; i++) {
    s = s + (i % 7);
    if (s.length > 40) s = s.slice(3) + "|";
    o = { k: o.k + i, p: i % 9 ? o.p : prev };
    prev = o;
    f = make(i);
    if (i % 13 == 0) list.push(f() + s.length);
  }
  return [s, o.k, f(), list.join(), o.p && o.p.k].join();
})`, () => [long, (i) => () => i * 2], none);

// nested loops: the turns of all are counted together
same(`(function (n) {
  let c = 0, t = 0;
  outer: for (let i = 0; i < n; i++) {
    for (let j = 0; j < 5; j++) {
      if (j == 3) continue outer;
      if (i % 100 == 99 && j == 2) continue;
      c = (c + i * j) | 0;
    }
  }
  do { t += c % 7; c = c / 2 | 0; } while (c > 3);
  while (true) {
    switch (t % 4) { case 0: t += 3; break; case 1: t += 9; break; default: t += 5; }
    if (t > n) break;
  }
  return [c, t].join();
})`, () => [long], none);

// doubles and big integers; parameters that change, arguments that are missing
same(`(function (n, a, b, c) {
  let d = 0.5, z = 1n, q = [0, 0];
  for (let i = 0; i < n; i++) {
    d = d * 1.5 % 77.7;
    z = z * 3n % 1000003n;
    q = [q[1], i, [1, 2, 3][i % 3]];
    a += i;
    if (i == n - 5) b = { v: a };
    c = c === undefined ? 1 : c + 1;
  }
  return [d, z, q.join(), a, b && b.v, c].join();
})`, () => [long, 1], none);

// an error after the move, in the loop and in a function that it calls
const store = `(function (n, at) {
  var o = {}, i;
  for (i = 0; i < n; i++) {
    if (i == at)
      o.x.y = 1;
  }
  return i;
})`;
assert(same(store, () => [long, long - 1], none).includes("<input>:5:"), true);
same(store, () => [long, 3], none);
assert(same(`(function (n, g) {
  let r = 0;
  for (let i = 0; i < n; i++)
    r += g(i);
  return r;
})`, () => [long, (i) => { if (i == long - 1) throw new Error("callee"); return i; }], none).includes("<input>:4:"), true);

// a variable that is read before its declaration, only after the move
assert(same("(function (n) { let c = 0; for (;;) { c++; if (c > n) c += late; } let late = 1; })", () => [long], () => [1]).startsWith("ReferenceError"), true);
assert(same("(function (n, k) { let c = 0; while (c < n) { if (c == k) x; let x = c; c = x + 1; } return c; })", () => [long, long - 1], none).startsWith("ReferenceError"), true);

// values on the operand stack at the head, and loops in try
same("(function (n, k) { let r = 0; switch (typeof k) { case 'number': for (let i = 0; i < n; i++) r += i; break; case 'object': r = 7; } return r; })", () => [long, 1], none);
same("(function (n) { let r = 0; for (const x of [1, 2, 3]) for (let i = 0; i < n; i++) r += x; for (let k in { a: 1, b: 2 }) r += k; return r; })", () => [long], none);
same("(function (n) { let r = 0; for (let i = 0; i < n; i++) { try { if (i % 50 == 49) throw i; r += i; } catch (e) { r -= e; } finally { r++; } } try { for (let i = 0; i < n; i++) r += i; } finally { r *= 2; } return r; })", () => [long], none);

// this
for (const self of [undefined, 3, "s"]) {
    same("(function (n) { 'use strict'; let c = 0; while (n-- > 0) c += typeof this == 'number' ? this : 1; return c; })", () => [long], none, self);
    same("(function (n) { let c = 0; while (n-- > 0) c += typeof this == 'object' ? 1 : 100; return c; })", () => [long], none, self);
}

// constructors
const base = () => run("(class Base { constructor(n) { this.s = 0; for (let i = 0; i < n; i++) this.s += i; this.t = new.target.name; } })");
const derived = (Base) => run(`((Base) => class Derived extends Base {
  constructor(n) { let k = 0; for (let i = 0; i < n; i++) k += i; super(n); for (let i = 0; i < n; i++) this.s++; this.k = k; }
})`)(Base);
const Base = base(), Derived = derived(base()), sum = long * (long - 1) / 2;
for (let i = 0; i < 3; i++) {
    assert(JSON.stringify(new Base(long)), JSON.stringify({ s: sum, t: "Base" }));
    const d = new Derived(long);
    assert(JSON.stringify(d), JSON.stringify({ s: sum + long, t: "Derived", k: sum }));
    assert(d instanceof Derived, true);
}
const Plain = () => run("(function Plain(n, other) { this.a = 0; for (let i = 0; i < n; i++) this.a++; if (other) return { other: this.a }; })");
for (const other of [false, true])
    assert(JSON.stringify(new (Plain())(long, other)), JSON.stringify(other ? { other: long } : { a: long }));

// the loop calls its own function, which then has more than one activation
for (const turns of [100, long]) {
    same(`(function (n, self, d) {
  let r = 0;
  for (let i = 0; i < n; i++) {
    if (d > 0 && (i == 3 || i == n - 2)) r += self(n, self, d - 1) * 2;
    r = (r + i % 3) | 0;
  }
  return r;
})`, () => [turns, rec, 2], none);
}
function rec(n, self, d) {
    return d > 0 ? rec(n, self, d - 1) + n : n;
}
const knot = () => run("(function () { const f = function (n, d) { let r = 0; for (let i = 0; i < n; i++) { if (d > 0 && (i == 3 || i == n - 2)) r += f(n, d - 1) * 2; r = (r + i % 3) | 0; } return r; }; return f; })()");
const hot = knot();
hot(0, 0);
hot(0, 0);
assert(knot()(long, 3), hot(long, 3));
