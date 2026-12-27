import { assert, assertThrows } from "./assert.js";

const value = (text) => (0, eval)(text);
assert(value("09.1_2"), 9.12);
assert(value("08.5e1_0"), 8.5e10);
assert(value("09e1_0"), 9e10);
assert(value("0.1_2"), 0.12);
for (const text of ["09_1", "09._1", "09.1_", "09.1__2", "0_9.1", "010_1", "010.5"])
    assertThrows(SyntaxError, () => value(text));
