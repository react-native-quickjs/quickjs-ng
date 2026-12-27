import { assert, assertThrows } from "./assert.js";

const run = (text) => (0, eval)(text);

/* a pattern's variable has no value before its turn, in a catch clause too */
assertThrows(ReferenceError, () => run("try { throw {}; } catch ({ a = b, b }) { }"));
assertThrows(ReferenceError, () => run("try { throw {}; } catch ({ a = (() => b)(), b }) { }"));
assert(run("try { throw { b: 2 }; } catch ({ b, a = b }) { a + b; }"), 4);
assert(run("try { throw [1, 2]; } catch ([a, b]) { a + b; }"), 3);

/* a computed key among the parameters doesn't see the body's variables */
assert(run("var y = 'out'; (function ({ [y]: x }) { var y = 'in'; return x + y; })({ out: 1, in: 2 })"), "1in");
assert(run("(function (p, { [p]: q }) { var p = 'b'; return q + p; })('a', { a: 1, b: 2 })"), "1b");
assertThrows(ReferenceError, () => run("(function ({ [p]: p }) { })({})"));

/* a lexical declaration in the body cannot take a parameter's name */
for (const text of [
    "(function ({ x }) { let x; })",
    "(function ([x]) { const x = 1; })",
    "(function ({ a: [x] = [] }) { class x {} })",
    "(({ x }) => { let x; })",
    "(async function ({ x }) { let x; })",
    "(function (...[x]) { let x; })",
])
    assertThrows(SyntaxError, () => run(text));
assert(run("(function ({ x }) { { let x = 2; } return x; })({ x: 1 })"), 1);
assert(run("(function ({ x }) { var x; return x; })({ x: 1 })"), 1);
assert(run("(function ({ x }, y = 1) { let z = x + y; return z; })({ x: 1 })"), 2);

/* a call through a parenthesised optional chain keeps the object */
class C {
    #m() { return this; }
    static #s() { return this; }
    static call(o) { return (o?.#m)(); }
    static callStatic() { return (C?.#s)(1, 2); }
}
const c = new C();
assert(C.call(c), c);
assert(C.callStatic(), C);
assertThrows(TypeError, () => C.call(null));
