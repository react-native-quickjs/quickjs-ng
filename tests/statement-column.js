/* The position of an error is that of the operation that fails, also where the compiler joins the instructions around it into one and where the
   parts of a loop are moved. In each source `@` is before the place that the stack names. */
import { assert } from "./assert.js";

const compile = (0, eval);

function check(marked, ...args) {
    const at = marked.indexOf("@"), source = marked.replace("@", "");
    const before = source.slice(0, at).split("\n");
    const f = compile("(" + source + ")");
    let stack;
    try {
        f(...args);
    } catch (e) {
        stack = e.stack;
    }
    const place = /:(\d+):(\d+)\)/.exec(stack.split("\n")[0]);
    /* the parenthesis is in the first line */
    assert(place[1] + ":" + place[2], before.length + ":" + (before.at(-1).length + (before.length == 1 ? 2 : 1)), marked);
}

/* a variable is assigned and read in the next statement */
check("function f(v) { let l; l = v; +@l; }", 1n);
check("function f(v) { let l; l = v; new @l; }", 1);
check("function f(v) { let l;\n l = v;\n   +@l; }", 1n);
check("function f(v) { let l; l = v;@ l(); }", 1);
check("function f(v) { let l; l = v; l >>> @l; }", 1n);
/* two variables are read together */
check("function f(v) { let a = v, b = 1; return a - @b; }", 1n);
check("function f(v) { let a = v, b = 1; return a + @b; }", 1n);
check("function f(v) { let a = v, b = 1; return a[@b]; }", undefined);
check("function f(v) { let a = v, b = 1; return a[@b].c; }", null);
/* the parts of loops, whose code is not in the order of the source */
check("function f(v) { for (let i = 0; i < 2; @v.a.b) i++; }", {});
check("function f(v) { for (let i = 0; i < 2; i++) @v.a.b; }", {});
check("function f(v) { for (let i = 0; @v.a.b; i++) v; }", {});
check("function f(v) { for (let i = 0; i < 2; v.a.b, i++) { v.a.b; @v.a.b.c.d; } }", { a: { b: {} } });
check("function f(v) { for (@v.a.b.c of [1]) v; }", { a: {} });
check("function f(v) { for (v.a.b of [1]) @v.c.d; }", { a: {} });
check("function f(v) { for (const x in v) @v.c.d; }", { a: {} });
/* what is assigned to is read first */
check("function f(v) { @v.a.b.c += 1; }", { a: {} });
check("function f(v) { @v.a.b.c++; }", { a: {} });
check("function f(v) { v.a = 1; @v.a.b.c; }", {});
check("function f(v) { @v?.a.b.c; }", { a: {} });
check("function f(v) { v.a?.b; v.c@.d(); }", { c: {} });
