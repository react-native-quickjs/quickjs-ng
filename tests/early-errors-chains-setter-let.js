/* Sources that are syntax errors before anything runs, each next to one that looks alike and is valid. */
import { assert, assertThrows } from "./assert.js";

const bad = (s) => assertThrows(SyntaxError, () => new Function(s));
const good = (s) => new Function(s);

for (const s of ["new a?.b()", "new a?.()", "new a.b?.c", "new (a)?.[0]()"])
    bad(s);
for (const s of ["new a()?.b", "new (a?.b)()", "new a(b?.c)", "new a[b?.c]()", "new new a()()?.b", "a?.b(new c)"])
    good(s);

for (const s of ["this?.#a", "(this?.#a)", "((this?.#a))", "this?.b.#a", "this.b?.c.#a", "this.#a", "this.b?.#a"])
    bad(`class A { #a; m() { delete ${s}; } }`);
for (const s of ["this?.#a.b", "this?.#a[0]", "(0, this?.#a)", "(b ? c : this?.#a)", "this?.#a()", "(() => this?.#a)", "this?.b"])
    good(`class A { #a; m() { delete ${s}; } }`);
bad("class A { #a; m() { this?.#a = 1; } }");
bad("class A { #a; m() { this?.#a++; } }");

for (const s of ["class A { set a(...b) {} }", "class A { static set #a(...b) {} }", "({ set a(...b) {} })", "({ set a(...[b]) {} })"])
    bad(s);
for (const s of ["class A { set a([...b]) {} }", "({ set a(b) {} })", "({ set(...b) {} })", "({ a(...b) {} })"])
    good(s);

bad("for (let.x of c);");
bad("for (let().x of c);");
bad("async () => { for await (let.x of c); }");
for (const s of ["for (let.x in c);", "for (let.x;;) break;", "for (let of c);", "for (let of of c);", "for ((let).x of c);", "for (let.x = 1;;) break;"])
    s === "for (let of c);" ? bad(s) : good(s);

class A {
    #a = { b: 1 };
    static drop(o) { return [delete o?.#a.b, o?.#a.b, delete (0, o?.#a)]; }
}
assert(String(A.drop(new A())), "true,,true");
assert(String(A.drop(null)), "true,,true");
