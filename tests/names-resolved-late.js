/* A function of source compiled at run time finds the variables around it at its first call as when it was compiled, whatever has happened since. */
import * as std from "qjs:std";
import { assert } from "./assert.js";

const run = (body) => (0, eval)("(function () { 'use strict'; const lexical = 0; " + body + " })()");
const loose = (body) => (0, eval)("(function () { let lexical = 0; " + body + " })()");
const error = (f) => { try { f(); } catch (e) { return e.name + ": " + e.message; } return "none"; };

for (let round = 0; round < 3; round++) {
    /* captured by a function that is first called later, through others that were never called */
    let r = run(`let a = 1, b = 2; { let a = 10; var inner = () => { const c = a + b; return () => { a++; return () => a + b + c; }; }; } b = 5; return [inner, () => a, () => b];`);
    std.gc();
    assert(r[0]()()(), 11 + 5 + 15);
    assert(r[1](), 1); assert(r[2](), 5);
    /* a loop gives each function its own variable */
    r = run(`const fs = []; for (let i = 0; i < 4; i++) { let sq = i * i; fs.push(() => { i += 10; return i + sq; }); } return fs;`);
    assert(r.map((f) => f()).join(), "10,12,16,22");
    assert(r.map((f) => f()).join(), "20,22,26,32");
    /* called while the function around it runs, before and after its variables have a value */
    assert(error(() => run(`f(); let x = 1; function f() { return x; }`)), "ReferenceError: x is not initialized");
    assert(run(`let n = 0; function f(k) { n++; return k ? f(k - 1) + g(k) : 0; } function g(k) { return k + n; } return f(4) + "," + n;`), "30,5");
    assert(run(`let v = 1; const get = () => v; const first = get(); v = 2; return [first, get()].join();`), "1,2");
    /* this, new.target, arguments and super of the function around an arrow */
    r = run(`class B { constructor(x) { this.x = x; } m() { return "B" + this.x; } static s() { return "S"; } }
        class C extends B { #p = 7; f = () => this.x + this.#p; static #count = 0; static { this.made = () => C.#count; }
            constructor(x) { const t = () => new.target; super(x); C.#count++; this.t = t; this.args = () => arguments.length; }
            m() { return (() => (() => super.m() + "C")())(); } get p() { return (() => this.#p)(); } set p(v) { (() => { this.#p = v; })(); }
            has(o) { return (() => #p in o)(); } #priv(y) { return y * 2; } callPriv(y) { return [1].map(() => this.#priv(y))[0]; } static s() { return (() => super.s() + "C")(); } }
        return C;`);
    const c = new r(5, 6, 7);
    assert(c.f(), 12); assert(c.t() === r); assert(c.args(), 3); assert(c.m(), "B5C"); assert(c.p, 7); c.p = 9; assert(c.f(), 14);
    assert(c.has(c)); assert(!c.has({})); assert(c.callPriv(4), 8); assert(r.s(), "SC"); assert(r.made(), 1);
    assert(error(() => c.p.x.y).startsWith("TypeError"));
    /* parameters with a scope of their own, and a function's own name there */
    assert(run(`const z = 3; return ((a, f = () => a + z, { b = f(), ...rest } = {}, [d = b] = []) => { let g = () => a + b; b = 100; return [a, f(), b, d, g(), Object.keys(rest).length].join(); })(1);`), "1,4,100,4,101,0");
    assert(run(`const o = { f: function f(a = f, b = () => f) { return a === f && b() === f; } }; return o.f();`), true);
    assert(run(`var x = "outer"; return (function (p = () => x) { var x = "inner"; return p() + x; })();`), "outerinner");
    /* the name that a place gives a function is not a name in it */
    globalThis.given = "global";
    assert(loose(`const o = { given: () => typeof given, other: function () { return given; } }; return o.given() + o.other();`), "stringglobal");
    assert(run(`const given = () => given.name; return given();`), "given");
    /* a constant, a function's own name and an undeclared name are assigned */
    assert(error(() => run(`const k = 1; (() => { k = 2; })();`)), "TypeError: 'k' is read-only");
    assert(error(() => run(`(function own() { (() => { own = 1; })(); })();`)), "TypeError: 'own' is read-only");
    assert(loose(`return (function own() { (() => { own = 1; })(); return typeof own; })();`), "function");
    assert(error(() => run(`(() => { undeclaredName = 1; })();`)).startsWith("ReferenceError"));
    assert(loose(`(() => { madeGlobal = 41; })(); return (() => typeof madeGlobal + delete globalThis.madeGlobal)();`), "numbertrue");
    /* after code that cannot run */
    assert(run(`let u = 1; const f = (q) => { if (q) { return 1; u = 5; for (;;) { u++; } } for (const w of [1]) { if (w) break; continue; } return () => u; }; return f(0)();`), 1);
    assert(run(`let u = 1; const f = (q) => { switch (q) { case 1: return "one"; break; case 2: { return u; } default: throw u; } }; return f(1) + f(2);`), "one1");
    /* a direct eval and a with statement around the function, beside it, and in it */
    assert(loose(`let q = 1; const f = () => () => q + w; eval("var w = 5"); return f()();`), 6);
    assert(loose(`let q = 1; { let q = 2; var g = () => eval("q"); } return g() + (() => q)();`), 3);
    assert(loose(`let q = 1; const o = { q: 7 }; with (o) { var h = () => () => q; } o.q = 8; const a = h()(); delete o.q; return a + "," + h()();`), "8,1");
    /* suspended functions */
    assert(run(`let n = 3; function* g(k = n) { while (k--) yield (() => k + n)(); } return [...g()].join();`), "5,4,3");
    /* the text and the position */
    r = run(`let pos = 1;\n return function where() { return () => {\n null.x; }; }`);
    assert(r.toString(), "function where() { return () => {\n null.x; }; }");
    let line = 0;
    try { r()(); } catch (e) { line = e.stack; }
    assert(/:3:\d+/.test(line), true, line);
}
/* an undeclared private name is an error of the whole source, before anything runs */
globalThis.ran = false;
assert(error(() => (0, eval)("ran = true; class P { #a; m() { return () => () => this.#b; } }")), "SyntaxError: undefined private field '#b'");
assert(ran, false);
let ok = "";
(async () => { ok += await run(`let d = 2; const wait = async (x = d) => { await null; return (() => x + d)(); }; return wait();`); })().then(() => assert(ok, "4"));
/* a name that means one variable among the parameters and another in the body */
for (let round = 0; round < 3; round++) {
    const r = run(`let x = "outer", y = 1; const f = (p = x, q = () => x + y, { x: s = x } = {}) => { var x = "body"; const g = () => x; y++; return () => [p, q(), s, g(), x].join(); };
        const before = f(); x = "changed"; return [before(), f("given")()].join(" ");`);
    assert(r, "outer,changed2,outer,body,body given,changed3,changed,body,body");
}
