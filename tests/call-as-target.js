import { assert, assertThrows } from "./assert.js";

// In sloppy code a call may stand where a variable or property is needed: it runs, and what follows is a ReferenceError.
const sloppy = (0, eval);
const ran = globalThis.ran = [];
globalThis.f = function () { ran.push("f"); return { valueOf() { ran.push("v"); return 1 } } };
globalThis.g = function () { ran.push("g"); return 1 };
globalThis.o = { f };
globalThis.async = f;

function runs(text, calls = "f") {
    ran.length = 0;
    assertThrows(ReferenceError, () => sloppy(text));
    assert(ran.join(), calls, text);
}
for (const text of ["f() = g()", "f() += g()", "f() **= g()", "f()++", "f()--", "++f()", "--f()", "(f()) = g()", "((f())) = g()", "o.f() = g()", "o['f']() = g()",
                    "f(...[1]) = g()", "o.f(...[1]) = g()", "async() = g()", "async(1) = g()", "f(f() = g())", "f() = f() = g()", "for (f() of [1, 2]);", "for (f() in o);",
                    "for (f() = g(); ;);", "`${f() = g()}`", "typeof f()++", "(function () { f() = g() })()", "with (o) f() = g()", "switch (f() = g()) {}"])
    runs(text);
runs("eval('1') = g()", "");
runs("f(), f() = g()", "f,f");
runs("function h() { try { f() = g() } finally { g() } } h()", "f,g");
sloppy("for (f() of []); for (f() in {});");
sloppy("function never() { f() = 1; f()++ }");
{
    const h = sloppy("(function (x) { if (x) f() = g(); return x })");
    for (let i = 0; i < 2000; i++) assert(h(0), 0);
    assertThrows(ReferenceError, () => h(1));
}
for (const text of ["'use strict'; f() = 1", "'use strict'; f()++", "class A { x = f() = 1 }", "f`a` = 1", "(f`a`) = 1", "f()`a` = 1", "f?.() = 1", "f?.().x() = 1",
                    "new f() = 1", "new f(...[1]) = 1", "new f = 1", "f() &&= 1", "f() ||= 1", "f() ??= 1", "[f()] = [1]", "[...f()] = [1]", "({ a: f() } = {})", "(f(), f()) = 1",
                    "1 + f() = 1", "-f() = 1", "delete f() = 1", "import('x') = 1", "f() => 1"])
    assertThrows(SyntaxError, () => sloppy(text));
