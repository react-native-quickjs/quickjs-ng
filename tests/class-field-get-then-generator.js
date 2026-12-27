import { assert, assertThrows } from "./assert.js";

// A field named get or set ends with its line, so a generator can follow.
for (const name of ["get", "set"]) {
    const A = (0, eval)(`(class { ${name}\n*a() { yield 1 } })`), B = (0, eval)(`(class { static ${name}\n*a() { yield 1 } })`);
    assert(Object.hasOwn(new A, name));
    assert([...new A().a()].join(), "1");
    assert(Object.hasOwn(B, name));
    assertThrows(SyntaxError, () => (0, eval)(`(class { ${name} *a() {} })`));
    assertThrows(SyntaxError, () => (0, eval)(`({ ${name}\n*a() {} })`));
}
