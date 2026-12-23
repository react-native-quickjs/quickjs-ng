/* A function that is called while its first call is still running gets its optimized program then. The calls that run go on in the old one, and
   nobody can tell: results, variables, positions, caches and loops are the same as in a function that had one program all along. */
import * as std from "qjs:std";
import { assert } from "./assert.js";

const run = (src) => (0, eval)(src);
/* many objects made and freed, and a collection */
const churn = () => { const a = []; for (let i = 0; i < 200; i++) a.push({ i, s: "s" + i, l: [i] }); std.gc(); return a.length; };

function outcome(f, args) {
    const log = [];
    let r;
    try {
        r = JSON.stringify(f(log, ...args));
    } catch (e) {
        r = "";
        for (; e; e = e.cause)
            r += `${e.name} ${e.message} ${e.stack.split("\n").filter((l) => l.includes("<input>")).join("|")};`;
    }
    return r + log.join();
}

/* A function that ran some times has only optimized programs inside. */
function same(source, ...args) {
    const hot = run(source);
    for (let i = 0; i < 4; i++)
        outcome(hot, args);
    const want = outcome(hot, args);
    for (let i = 0; i < 3; i++) {
        const cold = run(source);
        for (let k = 0; k < 3; k++)
            assert(outcome(cold, args), want, source);
    }
    return want;
}

// through a property: a method of a class and of an object, a static one, a private one
assert(same(`(function (log, n) { class T { fib(n) { return n < 2 ? n : this.fib(n - 1) + this.fib(n - 2); } } return new T().fib(n); })`, 15), "610");
assert(same(`(function (log, n) { const o = { fib: function (n) { return n < 2 ? n : this.fib(n - 1) + this.fib(n - 2); } }; return o.fib(n); })`, 15), "610");
assert(same(`(function (log, n) { class S { static f(n) { return n ? S.f(n - 1) + "x" : ""; } } return S.f(n); })`, 5), '"xxxxx"');
assert(same(`(function (log, n) { class P { #f(n) { return n ? this.#f(n - 1) + "y" : ""; } go(n) { return this.#f(n); } } return new P().go(n); })`, 5), '"yyyyy"');

// functions that call each other, with literals, templates and constants after the call, and a collection while they run
same(`(function (log, n, churn) {
  let b;
  const a = function (n) { const o = { n, t: "a", l: [1, 2.5, "c"] }; const r = n < 1 ? [churn()] : b(n - 1);
    r.push(o.t + o.n + o.l[1], 1.25, /x/g.source, \`t\${n}\`, 12345678901234567890n + ""); return r; };
  b = function (n) { const r = n < 1 ? [churn()] : a(n - 1); r.push({ b: n, c: "k" }.c + n, (() => n * 2.5)()); return r; };
  return a(n);
})`, 6, churn);

// variables that closures have, made before and after the call
same(`(function (log, n, churn) {
  const fs = [];
  const o = { f(n) { let v = n, w = "w" + n; fs.push(() => v++ + w); if (n) this.g(n - 1); else churn(); fs.push(() => w += v); v += 10; return fs.length; },
    g(n) { let v = { n }; fs.push(() => v.n--); const r = this.f(n); v = { n: v.n + r }; return r; } };
  o.f(n);
  return [fs.map((f) => f()), fs.map((f) => f())];
})`, 4, churn);

// a throw through several calls that go on in old programs; each of them sees it, and the last makes a new one
const thrown = same(`(function (log, n, churn) {
  const o = {
    one(n) { let r;
      try { r = n ? this.two(n - 1) : null.x; }
      finally { log.push("one" + n); churn(); }
      return r; },
    two(n) { const keep = { n };
      const r = this.three(n);
      return [keep, r]; },
    three(n) {
      try { return this.one(n);
      } catch (e) { log.push("three" + n + (e.stack.split("\\n").length > 3));
        if (n < 2) throw e;
        throw new Error("again", { cause: e }); } },
  };
  return o.one(n);
})`, 4, churn);
assert(thrown.split(";")[0].match(/\d+:\d+/g).join(" "), "14:43 8:28 4:34 16:16");

// the stack read in the innermost call
assert(JSON.parse(same(`(function (log, n) {
  const o = { f(n) { return n ? this.g(n - 1)
      : new Error("here").stack.split("\\n").slice(0, 6).join("\\n"); },
    g(n) { return n ? this.f(n - 1) + "" :
      new Error("here").stack.split("\\n").slice(0, 6).join("\\n"); } };
  return o.f(n);
})`, 4)).split("\n").map((l) => l.match(/\d+:\d+/)[0]).join(" "), "3:13 4:34 2:44 4:34 2:44 6:14");

// a generator, a callback, a sort, a getter, a setter, a conversion, a constructor and a proxy between the calls
same(`(function (log, n, churn) {
  const o = {
    gen: function (n) { const f = function* () { yield n; if (n) yield* o.gen(n - 1); else churn(); }; const r = [...f()]; return r.concat("g" + n); },
    map: function (n) { return n ? [1, 2].map((x) => o.map(n - 1) + x + n).join("") : "m"; },
    srt: function (n) { return n ? [3, 1, 2].sort((a, b) => (o.srt(n - 1), a - b)).join("") + n : ""; },
    d: 0,
    get got() { const d = this.d++; return d < 6 ? "x" + this.got + d + this.last + this.tail : "end"; }, tail: "t",
    set put(v) { if (v) this.put = v - 1; this["p" + v] = v; this.last = v; this.q = [v]; },
    valueOf() { return this.d++ < 12 ? +this + 1 : 100; },
  };
  const P = function (n) { this.n = n; this.k = n ? new this.constructor(n - 1) : null; this.z = n * 1.5; };
  const px = new Proxy({}, { get: function (t, k, r) { return k > 0 ? r[k - 1] + k : "p"; } });
  o.put = 5;
  return [o.gen(n), o.map(n), o.got, +o, o.srt(2), new P(n), px[n], Object.keys(o).join(), o.last];
})`, 3, churn);

// reads and writes that miss their cache in the call that goes on, with an accessor that makes it so
same(`(function (log, n) {
  const make = [(n) => ({ a: 1, get v() { return n ? walk(n - 1) : 0; }, set v(x) { if (n) walk(n - 1); this.s = x; } }), (n) => ({ v: n, b: 2 }), (n) => ({ c: 3, d: 4, v: n })];
  const walk = function (n) {
    let t = 0;
    const p = make[0](n), q = make[1](n), r = make[2](n);
    t += p.v; t += q.v; t += r.v; t += p.a; t += q.b; t += r.c;
    p.v = t; q.v = t; r.v = t; p.w = t; q.w = t; r.w = t;
    return t + p.s + q.w + r.w + r.d;
  };
  return walk(n);
})`, 5);

// a cache of the call that goes on is filled after the accessor: through a prototype, from a site that saw other objects before, and with a
// property that the accessor made a plain one
same(`(function (log, n, churn) {
  class A { constructor(n) { this.n = n; } get v() { return this.n ? read(this.n - 1) : churn(); } set v(x) { log.push(x); if (this.n) write(this.n - 1); else churn(); } }
  class B extends A { }
  class C extends B { get [Symbol.toStringTag]() { return "C" + (this.n ? read(this.n - 1) : ""); } }
  const once = (n) => ({ n, get v() { const v = n ? read(n - 1) : churn(); Object.defineProperty(this, "v", { value: v, writable: true, configurable: true, enumerable: true }); return v; } });
  const bound = (n) => { const o = { n }, define = (d) => Object.defineProperty(o, "v", { ...d, configurable: true });
    return define({ get: function () { const v = n ? read(n - 1) : churn(); define({ value: v, writable: true }); return v; }.bind(o) }); };
  const pick = (n, k) => [bound, (n) => new A(n), (n) => new B(n), (n) => new C(n), (n) => ({ v: n }), once][k](n);
  const read = function (n) { const p = pick(n, 0), q = pick(n, 3), r = pick(n, 5), k = "v"; return [p.v, p.n, q.v, r.v, r.v, q[k], "v" in p, \`\${q}\`.length, Reflect.get(p, "v", p)].flat().length; };
  const write = function (n) { const p = pick(n, 1), q = pick(n, 2); p.v = n; p.w = n; q.w = n; p.v = q.w; q.u = p.w; log.push(p.w + q.u); return Reflect.set(p, "v", n, p); };
  return [read(n), write(n)];
})`, 2, churn);

// an iterator that is closed by an exception, and calls the function, which then catches it
same(`(function (log, n, churn) {
  const it = (n) => ({ [Symbol.iterator]() { return this; }, next() { return { done: false, value: undefined }; }, return() { log.push("c" + n, n ? o.f(n - 1) : churn()); return {}; } });
  const o = { f(n) {
    let a = "a" + n, b = [n, a];
    try {
      const [x = null[a]] = it(n);
      a = x;
    } catch (e) {
      a += e.name + b.length + n * 2.5;
      log.push(e.stack.match(/\\d+:\\d+/)[0]); }
    return a + b; } };
  return o.f(n);
})`, 3, churn);

// loops: in the call that goes on, before and after the one inside; long enough to leave the old program, and not
for (const turns of [3, 700, 5000]) {
    same(`(function (log, n, turns) {
  const o = { f(n) {
    let t = 0, s = "";
    for (let i = 0; i < turns; i++) { t = (t * 31 + i) % 1000003; if (i % 500 == 3) s += i; }
    if (n) { const r = this.f(n - 1); t += r.t; s += r.s; }
    for (let i = 0; i < turns; i++) { t = (t * 7 + i) % 1000003; if (i % 700 == 5) s += "|" + i; }
    return { t, s }; },
  g(n) { let t = 0;
    for (let i = 0; i < turns; i++) { if (i == 2 && n) t += this.g(n - 1); t = (t + i * n) % 99991; }
    if (n == 1) { let u = null; for (let i = 0; i < turns; i++) if (i == turns - 1) try { u.x; } catch (e) { log.push(e.stack.match(/\\d+:\\d+/)[0]); } }
    return t; } };
  return [o.f(n), o.g(n)];
})`, 3, turns);
}

// for-of and for-in around the call, left by a return, a break and a throw
same(`(function (log, n, churn) {
  const it = (n) => ({ i: 0, [Symbol.iterator]() { return this; }, next() { return { done: this.i > 3, value: this.i++ }; }, return() { log.push("close" + n); churn(); return {}; } });
  const o = { f(n) {
    for (const x of it(n)) {
      for (const k in { a: 1, b: 2 }) if (n && x == 1) { log.push(k + this.f(n - 1)); break; }
      if (x == 2 && n % 2) return "r" + n;
      if (x == 2) try { for (const y of it("in" + n)) if (n == 2) throw new Error("t" + this.f(n - 1)); else break; } catch (e) { log.push(e.message + e.stack.match(/\\d+:\\d+/)[0]); }
    }
    return "e" + n; } };
  return o.f(n);
})`, 4, churn);

// the stack runs out in the recursion
const deep = run("(function () { const o = { n: 0, f() { this.n++; return this.f() + 1; } }; return o; })()");
for (let i = 0; i < 3; i++) {
    let e;
    try { deep.f(); } catch (x) { e = x; }
    assert(e instanceof RangeError || e instanceof InternalError, true);
    assert(deep.n > 100, true);
}
