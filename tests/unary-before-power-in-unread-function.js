import { assertThrows } from "./assert.js"

// A function that nobody has called yet is read in a hurry, and all early errors in it still count: https://tc39.es/ecma262/#sec-exp-operator
for (const text of ["-1 ** 2", "-a ** 2", "~1 ** 2", "!a ** 2", "typeof a ** 2", "void a ** 2", "delete a.b ** 2", "- -a ** 2", "-a++ ** 2", "-++a ** 2", "1 + -a ** 2"]) {
    for (const [before, after] of [["function f(a) { return ", " }"], ["const f = a => { ", " };"], ["class A { m(a) { return () => { ", " } } }"]])
        assertThrows(SyntaxError, () => (0, eval)(`${before}${text}${after}`))
}
assertThrows(SyntaxError, () => (0, eval)("async function f(a) { return await a ** 2 ** -1 ** 2 }"))
const right = (0, eval)("(function () { function f(a) { return [(-a) ** 2, 2 ** -a, ++a ** 2, a++ ** 2, a-- ** 2, 2 ** 3 ** a, -(a ** 2)] } return f })()")
if (String(right(1)) !== "1,0.5,4,4,9,512,-4") throw Error(String(right(1)))
