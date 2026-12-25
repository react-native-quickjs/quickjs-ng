/* An array literal of plain values: the elements, the array is a new one each time, and what follows a plain start. */
import { assert, assertThrows } from "./assert.js";

const same = (a, b) => { assert(a.length, b.length); for (let i = 0; i < b.length; i++) { assert(Object.is(a[i], b[i]), true, String(b[i])); assert(i in a); } };
const evals = (text) => (0, eval)("(" + text + ")");
const parts = [["1", 1], ["0", 0], ["-0", -0], ["-5", -5], ["123456789", 123456789], ["2147483648", 2147483648], ["-2147483648", -2147483648],
    ["1.5", 1.5], [".5", 0.5], ["5.", 5], ["1e3", 1000], ["1E-7", 1e-7], ["-1.25e+2", -125], ["0xff", 255], ["0xFFFFFFFF", 4294967295], ["-0x10", -16],
    ["0.1", 0.1], ["null", null], ["true", true], ["false", false], ["!0", true], ["!1", false], ["'a'", "a"], ['"12"', "12"], ["''", ""], ['"length"', "length"]];
for (const count of [1, 3, 7, 8, 9, 26, 31, 32, 33, 100, 1000]) {
    const texts = [], values = [];
    for (let i = 0; i < count; i++) { texts.push(parts[i % parts.length][0]); values.push(parts[i % parts.length][1]); }
    same(evals("[" + texts.join(",") + "]"), values);
    same(evals("[ " + texts.join(" ,\n\t") + " , ]"), values);
    /* something else after them */
    same(evals("[" + texts.join() + ", 1 + 2, 'x\\n', /* c */ 7, 2 * 3]"), values.concat([3, "x\n", 7, 6]));
    same(evals("[" + texts.join() + ", ...[1, 2], 3]"), values.concat([1, 2, 3]));
    let a = evals("[" + texts.join() + ",, 5,,]");
    assert(a.length, count + 3);
    assert(!(count in a) && a[count + 1] === 5 && !((count + 2) in a));
    a = evals("[" + texts.join() + ",,]");
    assert(a.length === count + 1 && !(count in a));
}
/* values that go on */
same(evals("[1, 2, 3, 4, 5, 6, 7, 8 + 1, 9]"), [1, 2, 3, 4, 5, 6, 7, 9, 9]);
same(evals("[1, 2, 3, 4, 5, 6, 7, 8, -9 - 1, 'a'.length, 1.5.toFixed(0), !0 && 5, null ?? 2]"), [1, 2, 3, 4, 5, 6, 7, 8, -10, 1, "2", 5, 2]);
assert(typeof evals("[1n, 2, 3, 4, 5, 6, 7, 8, 9]")[0], "bigint");
assert(evals("[1, 2, 3, 4, 5, 6, 7, 8, 9n]")[8] === 9n);
same(evals("[1_000, 0b11, 0o17, 1, 2, 3, 4, 5, 6]"), [1000, 3, 15, 1, 2, 3, 4, 5, 6]);
/* a new array at each evaluation */
function make() { return [1, 2, 3, 4, 5, 6, 7, 8, "nine", 10]; }
const first = make();
first.push(11); first[0] = "changed"; first.length = 3;
same(make(), [1, 2, 3, 4, 5, 6, 7, 8, "nine", 10]);
assert(make() !== make() && Array.isArray(make()) && Object.isExtensible(make()));
for (let i = 0; i < 50; i++) { const a = make(); a[8] = {}; assert(a.length, 10); }
/* patterns and errors */
let u = {}, v;
["a".length, 2];
[u["b"], v] = [1, 2, 3, 4, 5, 6, 7, 8, 9];
assert(u.b === 1 && v === 2);
assert(evals("(() => { var t = 'str'; ['x'.y, t] = [1, 2]; return t; })()"), 2);
for (const bad of ["[1, 2] = [3]", "[1, 2, 3, 4, 5, 6, 7, 8, 9] = 1", "([1, 2, 3]) => 1", "[1 2]", "[1,2,3,4,5,6,7,8,9", "[1,2,3,4,5,6,7,8,010", "[1,2,3a]", "[1,2,nullx]", "[1.2.3, 2]", "[tru", "['a"])
    assertThrows(Error, () => evals(bad));
/* the positions after line ends inside one */
try { evals("(function () { var a = [1,\n2,\r\n3, 4, 5, 6,\n7, 8, 9]; null.x; })()"); } catch (e) { assert(e.stack.includes(":4:"), true, e.stack); }
