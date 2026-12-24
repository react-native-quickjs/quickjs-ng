/* A getter, a setter or a handler of a proxy sees its caller at the property access that called it, also when that access is joined with the
   one before it into one instruction. In each source `@` is before the place. */
import { assert } from "./assert.js";

const compile = (0, eval);
let stack;

function note() {
    stack = new Error().stack;
    return { y: 1 };
}

/* the place of the frame of `name` */
function place(name) {
    const line = stack.split("\n").find((l) => l.includes("at " + name + " "));
    return line.replace(/.*:(\d+:\d+)\)$/, "$1");
}

function check(marked, name, run) {
    const at = marked.indexOf("@"), source = marked.replace("@", "");
    const before = source.slice(0, at).split("\n");
    const f = compile("(" + source + ")");
    for (let i = 0; i < 3; i++) { /* a function made from source is lowered again after its first call */
        stack = "";
        try {
            run(f);
        } catch (e) {
            stack = e.stack;
        }
        assert(place(name), before.length + ":" + (before.at(-1).length + (before.length == 1 ? 2 : 1)), marked);
    }
}

/* two reads in a row */
const o = { box: { get g() { return note(); } }, get first() { return note(); }, p: new Proxy({}, { get: note }) };
check("function f(o) { let n = 1;\n return n && @o.box.g; }", "f", (f) => f(o));
check("function f(o) { let n = 1;\n return n && @o.first.y; }", "f", (f) => f(o));
check("function f(o) { let n = 1;\n return n && @o.p.y; }", "f", (f) => f(o));
check("function f(o) { let n = 1;\n return n && @o.none.y; }", "f", (f) => f(o));

/* up to three stores in a row to one object: the place of a store is that of its value */
const proto = Object.defineProperty({ set s(v) { note(); } }, "fixed", { value: 1, writable: false });
function construct(f) {
    f.prototype = proto;
    return new f(1);
}
for (const name of ["s", "fixed"]) {
    const store = "this." + name + " = @a;";
    check("function C(a) { 'use strict'; " + store + " this.p = a; this.q = a; }", "C", construct);
    check("function C(a) { 'use strict'; this.p = a; " + store + " }", "C", construct);
    check("function C(a) { 'use strict'; this.p = a; " + store + " this.q = a; }", "C", construct);
    check("function C(a) { 'use strict'; this.p = a; this.q = a; " + store + " }", "C", construct);
    check("function C(a) { 'use strict'; this.p = a; this.q = a; this.r = a; " + store + " }", "C", construct);
    check("function C(a) { 'use strict';\n this.p = a;\n this.q = a;\n " + store + " }", "C", construct);
}
