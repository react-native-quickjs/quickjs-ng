import { assert, assertThrows } from "./assert.js";

// A class is strict mode code, its name included: it can be neither eval nor arguments.
for (const name of ["eval", "arguments"]) {
    for (const text of [`class ${name} {}`, `(class ${name} {})`, `(class ${name} extends Object {})`]) {
        assertThrows(SyntaxError, () => (0, eval)(text));
        assertThrows(SyntaxError, () => eval(text));
        assertThrows(SyntaxError, () => new Function(text));
    }
}
assert((0, eval)("(class { eval() { return 1 } arguments() { return 2 } })").name, "");
assert((0, eval)("(class evaluate {})").name, "evaluate");
