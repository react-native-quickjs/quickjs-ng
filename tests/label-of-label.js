// Every label right before a loop is a name of the loop for `continue`.
import { assert, assertThrows } from "./assert.js";

const run = (s) => new Function(s)();

assert(run("let n = 0; L: A: for (var i = 0; i < 3; i++) { n++; continue L; } return n;"), 3);
assert(run("let n = 0; A: B: C: do { n++; continue B; } while (n < 2); return n;"), 2);
assert(run("let n = 0; A: B: while (n < 4) { for (;;) { n++; continue A; } } return n;"), 4);
assert(run("let s = ''; A: B: for (const x of [1, 2, 3]) { for (const y of [4, 5]) { s += x + y; continue A; } } return s;"), "567");
assert(run("let s = ''; A: B: for (const x of [1, 2]) { try { continue A; } finally { s += x; } } return s;"), "12");
assert(run("A: B: for (;;) { break A; } return 1;"), 1);
// in a function that is only looked over until it is called
assert(run("function f() { let n = 0; A: B: for (; n < 5;) { n++; continue A; } return n; } return f();"), 5);
for (const s of ["A: { for (;;) { continue A; } }", "A: B: { for (;;) { continue A; } }", "A: B: { C: for (;;) { continue B; } }", "A: B: { continue A; }",
                 "A: A: for (;;) { }", "A: B: for (;;) { (() => { continue A; }); }"]) {
    assertThrows(SyntaxError, () => new Function(s));
    assertThrows(SyntaxError, () => new Function(`function f() { ${s} }`));
}
