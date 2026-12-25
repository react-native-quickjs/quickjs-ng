/* A function has any number of for-of loops and array patterns, one after the other and in each other, and each closes its iterator once. */
import { assert } from "./assert.js";

const nest = (n, inner, f) => { let s = inner; for (let i = n; i-- > 0;) s = f(s, i); return s; };
let closed = 0;
const one = { [Symbol.iterator]() { return { next() { return { value: 1, done: false }; }, return() { closed++; return {}; } }; } };

for (const n of [64, 65, 300]) {
    assert(new Function("let s = 0;" + "for (const x of [1, 2]) s += x;".repeat(n) + "return s;")(), 3 * n);
    assert(new Function("a", "let s = 0, x, y;" + "[x, y] = a; s += x + y;".repeat(n) + "return s;")([1, 2]), 3 * n);

    closed = 0;
    assert(new Function("one", "let s = 0;" + "for (const x of one) { s += x; if (s % 2) break; else continue; }".repeat(n) + "return s;")(one) >= n, true);
    assert(closed, n);
}

for (const n of [64, 65, 70]) {
    assert(new Function("let s = 0;" + nest(n, "s++;", (s, i) => `for (const x${i} of [1]) { ${s} }`) + "return s;")(), 1);
    assert([...new Function("return function* () {" + nest(n, "yield 5;", (s, i) => `for (const x${i} of [1]) { ${s} }`) + "}")()()].join(), "5");

    closed = 0;
    assert(new Function("one", nest(n, "return 7;", (s, i) => `for (const x${i} of one) { ${s} }`))(one), 7);
    assert(closed, n);

    closed = 0;
    let caught = 0;
    try {
        new Function("one", nest(n, "throw 8;", (s, i) => `for (const x${i} of one) { try { ${s} } finally { one.f = ${i}; } }`))(one);
    } catch (e) {
        caught = e;
    }
    assert(caught, 8);
    assert(closed, n);
    assert(one.f, 0);
}
