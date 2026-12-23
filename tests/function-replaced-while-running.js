/* A function without a loop runs a simple program at its first call and an optimized one from the next call that finds it not running. Its results, its
   variables and the positions in its errors do not depend on which one runs. */
import { assert } from "./assert.js";

const run = (src) => (0, eval)(src);
/* the line and column of the first `n` frames */
const at = (e, n) => e.stack.split("\n").slice(0, n).map((l) => l.replace(/^.*?(\d+:\d+)\)$/, "$1")).join(" ");

// it calls itself through another function
const pair = run(`(function () {
  function a(n) { return n ? { v: b(n - 1), l: [1, 2, 3] } : { v: 0, l: [] }; }
  function b(n) { return n ? { v: a(n - 1) } : 7; }
  return a;
})()`);
const six = '{"v":{"v":{"v":{"v":{"v":{"v":{"v":0,"l":[]}},"l":[1,2,3]}},"l":[1,2,3]}},"l":[1,2,3]}';
for (let i = 0; i < 4; i++)
    assert(JSON.stringify(pair(6)), six);

// through another name of its own
const fact = run("(function () { let f = function (n) { return n < 2 ? 1 : n * f(n - 1) }; return f })()");
for (let i = 0; i < 4; i++)
    assert(fact(10), 3628800);

// through a getter, and through a conversion
const o = run("({ d: 0, get g() { return this.d++ < 5 ? 'x' + this.g + this.d : 'end' }, valueOf() { return this.d++ < 9 ? +this + 1 : 100 } })");
assert(o.g, "xxxxxend66666");
assert(+o, 103);
assert(o.d, 10);
assert(+o, 100);

// as the callback of a sort, and of a map
const sorter = run("(function () { let depth = 0; function cmp(a, b) { depth++ < 3 ? [3, 1, 2].sort(cmp) : 0; return a - b } return cmp })()");
for (let i = 0; i < 3; i++)
    assert([5, 4, 3, 2, 1].sort(sorter).join(), "1,2,3,4,5");
const each = run("(function () { const each = (x) => x > 2 ? x : [x + 1, x + 2].map(each).join('|') + '`' + x; return each })()");
for (let i = 0; i < 3; i++)
    assert(each(0), "3|4`2|3`1|3|4`2`0");

// as a constructor
const C = run("(class C { constructor(n) { this.k = n ? new this.constructor(n - 1) : null; this.n = n * 1.5 } })");
for (let i = 0; i < 3; i++)
    assert(JSON.stringify(new C(2)), '{"k":{"k":{"k":null,"n":0},"n":1.5},"n":3}');

// an error from the first call and from later ones, and through several calls of it that end at once
const thrower = run(`(function (x) {
  var y = x.a;

  return y.b.c;
})`);
const deep = run(`(function () {
  function f(g, n) { if (n == 0) throw new Error("deep");
    return g(g, n - 1); }
  return f;
})()`);
for (let i = 0; i < 4; i++) {
    let e;
    try { thrower({ a: {} }); } catch (x) { e = x; }
    assert(e instanceof TypeError);
    assert(at(e, 1), "4:10");
    try { deep(deep, 3); } catch (x) { e = x; }
    assert(e.message, "deep");
    assert(at(e, 4), "2:44 3:21 3:21 3:21");
}

// an error made by the first program, whose position is read when the function has another one
const maker = run(`(function (n) {
  return n ? new Error("kept") :
    new Error("other");
})`);
const kept = maker(1);
for (let i = 0; i < 4; i++)
    assert(at(maker(0), 1), "3:9");
assert(at(kept, 1), "2:18");

// it runs out of stack; it can be called afterwards
const endless = run("(function () { let n = 0, stop = false; function a() { n++; return stop ? n : b() } function b() { return a() } return { a, set stop(v) { stop = v } } })()");
for (let i = 0; i < 2; i++) {
    let e;
    try { endless.a(); } catch (x) { e = x; }
    assert(e instanceof RangeError || e instanceof InternalError);
}
endless.stop = true;
assert(endless.a() > 10);

// closures and object literals of both programs live side by side
const mk = run("(function (a, b) { return { get: () => a + b, set: (v) => { a = v }, lit: { a, b, c: [1, 2, 3] }, n: arguments.length } })");
const m = [mk(1, 2), mk(3, 4), mk(5, 6)];
m.forEach((x, i) => x.set(10 * i));
assert(m.map((x) => x.get()).join(), "2,14,26");
assert(JSON.stringify(m.map((x) => x.lit)), '[{"a":1,"b":2,"c":[1,2,3]},{"a":3,"b":4,"c":[1,2,3]},{"a":5,"b":6,"c":[1,2,3]}]');
assert(m[0].n, 2);

// it removes itself while its first program runs
globalThis.gone = run("(function () { delete globalThis.gone; return [1, 2, 3].map((x) => x * 2).join() })");
assert(gone(), "2,4,6");
assert(typeof gone, "undefined");
