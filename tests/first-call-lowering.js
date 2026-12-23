// A function of a source evaluated at run time gets its register program at its first call. Nothing of that is visible.
import * as std from "qjs:std";
import { assert, assertThrows } from "./assert.js";

const ev = (0, eval);

// `undefined` is a constant only when no function around has a direct eval, also when the function is lowered after they returned
{
    const f = ev(`(function (s) { eval(s); return function () { return function () { return undefined; }; }; })`);
    assert(f("var undefined = 3")()(), 3);
    assert(f("")()(), undefined);
}

// what can be asked of a function that never ran
{
    const f = ev(`(function  g ( a, b = 1 ) { return a + b; })`);
    assert(f.toString(), "function  g ( a, b = 1 ) { return a + b; }");
    assert(f.name, "g");
    assert(f.length, 1);
    assert(f(1), 2);
    assert(f.toString(), "function  g ( a, b = 1 ) { return a + b; }");
}

// errors of the source come when it is evaluated, not at the call
assertThrows(SyntaxError, () => ev(`(function () { let a; let a; })`));
assertThrows(SyntaxError, () => ev(`(function () { return function () { break; }; })`));

// mapped arguments, captured parameters, this, new.target, home object, own name
{
    const o = ev(`({
        __proto__: { m() { return "p"; } },
        m() { return super.m() + "o"; },
        mapped: function (a) { arguments[0] = 5; return () => a; },
        loop: function (a, b) { let s = 0; for (let i = 0; i < arguments.length; i++) s += arguments[i]; return s; },
        nt: function () { return new.target; },
        fact: function f(n) { return n < 2 ? 1 : n * f(n - 1); },
        gen: function* (n) { try { while (n) yield n--; } finally { yield "end"; } },
        arrow() { return () => this; },
        lit: () => ({ a: 1, b: [1, 2, 3], c: \`x\${1 + 1}\` }),
        tag() { return (x => x)\`a\${1}b\`; },
        big(x) { switch (x) { case 1n: return "one"; default: return 2n ** 65n; } },
    })`);
    assert(o.m(), "po");
    assert(o.mapped(1)(), 5);
    assert(o.loop(1, 2, 3), 6);
    assert(new o.nt() === o.nt);
    assert(o.fact(5), 120);
    assert([...o.gen(2)].join(), "2,1,end");
    assert(o.arrow()(), o);
    assert(JSON.stringify(o.lit()), '{"a":1,"b":[1,2,3],"c":"x2"}');
    assert(o.tag(), o.tag());
    assert(o.big(1n), "one");
    assert(o.big(2n), 36893488147419103232n);
}

// classes: fields, private names, accessors, static blocks, a derived constructor
{
    const K = ev(`(class A { #x = 1; y = this.#x + 1; static z = 3; get x() { return this.#x; } set x(v) { this.#x = v; } static { this.w = () => this.z; } })`);
    const D = ev(`(function (K) { return class extends K { constructor(v) { super(); this.x = v; } }; })`)(K);
    const d = new D(7);
    assert(d.x, 7);
    assert(d.y, 2);
    assert(K.w(), 3);
}

// the position of an error thrown by a first call
{
    const f = ev(`(function () {\n\n    return nope.x;\n})`);
    for (let i = 0; i < 2; i++) {
        try {
            f();
            assert(false);
        } catch (e) {
            assert(e instanceof ReferenceError);
            assert(/<input>:3:/.test(e.stack), true, e.stack);
        }
    }
}

// the first calls come at the end of the stack: a RangeError, and the function works afterwards
{
    const fs = Array.from({ length: 50 }, (_, i) => ev(`(function (x) { let s = 0; for (const k of [x, ${i}]) s += k; return s; })`));
    let depth = 0;
    const dive = () => {
        depth++;
        try {
            dive();
        } catch (e) {
            assert(e instanceof RangeError || e instanceof InternalError);
            if (fs.length > 1) {
                const f = fs.pop();
                try { f(1); } catch (e) { assert(e instanceof RangeError || e instanceof InternalError); fs.unshift(f); throw e; }
            }
            throw e;
        }
    };
    try { dive(); } catch (e) {}
    fs.forEach(f => assert(f(1) >= 1));
}

// functions that never run are freed, with a cycle through their constants or without, and a waiting one keeps its constants
for (let i = 0; i < 200; i++) {
    const o = ev(`({ a: ${i}, f() { return { p${i}: 1, q: function () { return [\`t${i}\`, /r${i}/, 1n, (x => x)\`u${i}\`]; } }; }, g: function* () { yield* this.f().q(); } })`);
    o.self = o;
    if (i % 20 === 0) {
        const keep = ev(`(function () { return [\`k${i}\`, () => 2n ** 70n, { b: ${i} }, [1, 2, 3]]; })`);
        std.gc();
        const r = keep();
        std.gc();
        assert(r[0], "k" + i);
        assert(r[1](), 2n ** 70n);
        assert(r[2].b, i);
        assert(r[3].length, 3);
    }
    if (i % 3 === 0) assert(o.f()["p" + i], 1);
    if (i % 5 === 0) assert([...o.g()][3][0], "u" + i);
}
std.gc();
