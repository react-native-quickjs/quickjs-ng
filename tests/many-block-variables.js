/* A function with many variables finds them by name and scope: each use means the variable of the innermost block around it, whatever else
   has the same name, and the errors of declarations are the same as in a small function. */
import { assert } from "./assert.js";

const compile = (0, eval);
const error = (source) => { try { compile(source); } catch (e) { return e.name + ": " + e.message; } return "none"; };
const N = 300;

for (const strict of ["", "'use strict';"]) {
    /* blocks beside each other, blocks inside, a use before and behind the inner block, closures and the variable of the function */
    let source = "";
    for (let i = 0; i < N; i++) {
        source += `{ let e = ${i}, t${i} = e; { const e = t${i} + 1; { let u = e; { let e = u + 1; out.push(() => e); } out.push(e); } } out.push(e, () => e++); }\n`;
        if (i % 7 == 0)
            source += "out.push(e);\n";
    }
    const text = `(function (a, out) { ${strict} var e = "outer"; ${source} for (let e = 0, n = 0; e < 3; e++) { let n = e * 2; out.push(() => e + n); }
        try { throw 5; } catch (e) { out.push(e); { let a = e + 1; out.push(a); } } out.push(a, e, typeof t5, typeof out.none); return out; })`;
    const out = compile(text)("arg", []);
    let at = 0;
    for (let i = 0; i < N; i++) {
        assert(out[at++](), i + 2);
        assert(out[at++], i + 1);
        assert(out[at++], i);
        const f = out[at++];
        assert(f() + f(), 2 * i + 1);
        if (i % 7 == 0)
            assert(out[at++], "outer");
    }
    assert([out[at](), out[at + 1](), out[at + 2]()].join(), "0,3,6");
    assert(out.slice(at + 3).join(), "5,6,arg,outer,undefined,undefined");
}

/* what is declared after many others */
const many = Array.from({ length: N }, (_, i) => `var v${i} = ${i}; { let b = ${i}; }`).join("\n");
const inside = (body) => `(function (p) { ${many} ${body} })`;
assert(compile(inside("var v7; return v7;"))(), 7);
assert(compile(inside("var p; return p;"))("p"), "p");
assert(compile(inside("{ let v7 = 'inner'; { return v7; } }"))(), "inner");
assert(compile(inside("{ var late = 1; } { let late = 2; } return late;"))(), 1);
assert(compile(inside("{ function g() { return b2; } let b2 = 4; return g() + v299; }"))(), 303);
assert(compile(inside("return typeof g; { function g() {} }"))(), "undefined");
assert(compile(inside("{ function g() { return 1; } } return g();"))(), 1);
assert(compile(inside("{ let g = 5; { function g() { return 1; } } } return typeof g;"))(), "undefined");
assert(compile(inside("return arguments.length + (() => arguments[0])();"))(4), 5);
assert(compile(inside("return typeof b;"))(), "undefined");
const lexical = "SyntaxError: invalid redefinition of lexical identifier", variable = "SyntaxError: invalid redefinition of a variable";
assert(error(inside("let v7;")), variable);
assert(error(inside("{ let q; var q; }")), lexical);
assert(error(inside("{ let q; { var q; } }")), lexical);
assert(error(inside("{ { var q; } let q; }")), variable);
assert(error(inside("{ let q; let q; }")), lexical);
assert(error(inside("{ var q; } { let q; } var q;")), "none");
assert(error(inside("let p;")), "SyntaxError: invalid redefinition of parameter name");
assert(error(inside("try { } catch (c) { let c; }")), lexical);
assert(error(inside("try { } catch (c) { var c; }")), "none");

/* a variable is not initialized before its declaration, and another one of the name does not change that */
const early = (body) => { try { compile(inside(body))(); } catch (e) { return e.message; } return "none"; };
assert(early("{ let e = 1; { e; let k = e; } } { e2; let e2 = 1; }"), "e2 is not initialized");
assert(early("{ let e = 1; { const f = () => e; f(); let e = 2; } }"), "e is not initialized");
assert(early("{ let e = 1; { const f = () => e; let e = 2; f(); } }"), "none");

/* parameters with a scope of their own, `with` and eval */
assert(compile(inside("return ((x = v7, f = () => x) => { let b = 1; { let x = 2; b += x; } x = 9; return [f(), b, x].join(); })();"))(), "9,3,9");
assert(compile(inside("with ({ v7: 'with' }) { let b = 1; { return v7 + v8; } }"))(), "with8");
assert(compile(inside("{ let b = 'e'; { return eval('b + v7'); } }"))(), "e7");

/* the variable that a function in a block made is taken back by a declaration around the block, and made again by another block */
assert(compile(inside("let r = []; { { function g() { return 1; } } let g = 5; r.push(g); } r.push(typeof g); return r.join();"))(), "5,undefined");
assert(compile(inside("let r = []; { { function g() { return 1; } } let g = 5; r.push(g); } { function g() { return 2; } } r.push(g()); { let g = 3; { r.push(g); } } r.push(g()); return r.join();"))(), "5,2,3,2");
