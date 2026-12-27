import { assert, assertThrows } from "./assert.js";

// An object or array pattern is the whole left side of an assignment, never the operand of another operator.
for (const p of ["{}", "[]", "{ a }", "[a]"]) {
    for (const text of ["1 in P = 0", "1 + P = 0", "-P = 0", "!P = 0", "typeof P = 0", "x || P = 0", "x ?? P = 0", "new P = 0", "class A { #x; f() { #x in P = 0 } }"])
        assertThrows(SyntaxError, () => new Function(text.replace("P", p)));
    for (const text of ["(P = 0)", "x ? P : P = 0", "x = P = 0", "x => (P = 0)", "(1, P = 0)", "[P = 0]", "f(P = 0, P = 0)", "for (P of []);", "for (P = 0; ;);", "`${P = 0}`", "[...P = 0]"])
        new Function(text.replaceAll("P", p));
}
let a, b, c;
assert(([a, { b }] = [1, { b: 2 }], a + b), 3);
c = [a, b] = [b, a];
assert([a, b].join() + c.join(), "2,12,1");
assert((a ? [a] = [7] : [a] = [8]).join() + a, "77");
