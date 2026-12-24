/* Function.prototype.toString gives the exact text of every function, however many functions of its source are left, and after a collection. */
import * as std from "qjs:std";
import { assert } from "./assert.js";

const parts = {
    plain: "function plain(a, b) { return a + b; }",
    arrow: "(x) => x * 2",
    arrowBody: "async (x) => { await x; }",
    gen: "function* gen() { yield 1; }",
    klass: "class K extends Object { #p = 1; constructor() { super(); this.q = () => this.#p; } static s() { return '\u00e9\u{1f600}'; } get g() { return 1; } }",
    bare: "class { m() { return () => 'inner'; } }",
    nested: "function nested() { return function inner1() { return function inner2() { /* \u4e2d */ return 7; }; }; }",
};
const filler = Array.from({ length: 400 }, (_, i) => `function filler${i}(a) { /* ${"-".repeat(200)} */ return (b) => a + b + ${i}; }`).join("\n");
const source = "/* before \u4e2d */ (function () {\n" + filler + "\nreturn { " + Object.entries(parts).map(([k, v]) => `${k}: (${v})`).join(",\n") +
    ",\n fillers: [" + Array.from({ length: 400 }, (_, i) => "filler" + i).join() + "],\n thrower: function thrower() { null.x; } }; }) // after";

function check(o) {
    for (const k in parts) assert(o[k].toString(), parts[k]);
    assert(o.nested()().toString(), "function inner2() { /* \u4e2d */ return 7; }");
    assert(o.nested()()(), 7);
    assert(new o.bare().m().toString(), "() => 'inner'");
    assert(Object.getOwnPropertyDescriptor(o.klass.prototype, "g").get.toString(), "get g() { return 1; }");
    assert(o.klass.s.toString(), "s() { return '\u00e9\u{1f600}'; }");
    assert(new o.klass().q(), 1);
    let line;
    try { o.thrower(); } catch (e) { line = e.stack.split("\n")[0]; }
    return line;
}
function round(o) {
    const outer = o.toString();
    assert(outer, source.slice(source.indexOf("function ()"), source.lastIndexOf(")")));
    o = o();
    const line = check(o);
    o.fillers = o.fillers.filter((_, i) => i % 7 === 0); /* the rest is garbage */
    std.gc();
    assert(check(o), line);
    o.fillers.forEach((f, i) => { assert(f.toString().startsWith(`function filler${i * 7}(a)`)); assert(f(1)(2), 3 + i * 7); });
    o.fillers = null;
    for (let i = 0; i < 3; i++) { std.gc(); assert(check(o), line); }
    const one = o.nested; /* one function is left */
    o = null;
    std.gc(); std.gc();
    assert(one.toString(), parts.nested);
    assert(one()()(), 7);
    assert(one()().toString(), "function inner2() { /* \u4e2d */ return 7; }");
}
for (let i = 0; i < 3; i++) round((0, eval)(source));
round(std.evalScript(source));

/* two small functions beside a large text, functions that share nothing, none at all */
const big = (0, eval)("var f1 = function (a) { return a + 1; }; var t = '" + "x".repeat(100000) + "'; var f2 = (a) => a + 2; [f1, f2]");
std.gc();
assert(big.join("|"), "function (a) { return a + 1; }|(a) => a + 2");
assert((0, eval)("1 + 1"), 2);
assert(new Function("a", "b", "return () => a").toString(), "function anonymous(a,b\n) {\nreturn () => a\n}");
assert(new Function("a", "return () => a")(1).toString(), "() => a");
/* a failed compile keeps nothing */
for (let i = 0; i < 20; i++) { let e; try { (0, eval)(source + "\n)"); } catch (x) { e = x; } assert(e instanceof SyntaxError); }
/* a direct eval in a function */
assert((function () { let v = 5; return eval("[function () { return v; }, () => () => v]"); })().map(String).join("|"), "function () { return v; }|() => () => v");
