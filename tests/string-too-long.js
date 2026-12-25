/* A string that would be longer than the limit is a RangeError that can be caught, and a finally block runs. */
import { assert, assertThrows } from "./assert.js";

const big = "x".repeat(2 ** 28);
const log = [];
for (const join of [(s) => s + s, (s) => { s += s; return s; }, (s) => `${s}${s}`, (s) => s.concat(s), (s) => s.repeat(2), (s) => [s, s].join(""), (s) => s.padEnd(2 ** 30)]) {
    let s = big, name = "none";
    try {
        try {
            for (let i = 0; i < 3; i++)
                s = join(s);
        } finally {
            log.push(s.length);
        }
    } catch (e) {
        name = e.name;
    }
    assert(name, "RangeError");
}
assert(log.length, 7);
for (const n of log)
    assert(n < 2 ** 30, true);
