// Compiled code may take the only function object of a function for a constant. When there are more, it does not keep the first, or what that captured.
import * as std from "qjs:std";
function each(list, f) { let s = 0; for (let i = 0; i < list.length; i++) s += f(list[i]); return s; }
const list = Array.from({ length: 100 }, (_, i) => i);
const refs = [];
let sum = 0;
function round(times) {
    const big = { add: 1, rest: [1, 2, 3] };
    const f = (x) => x + big.add;
    for (let i = 0; i < times; i++) sum += each(list, f);
    refs.push(new WeakRef(big));
}
round(20000);
for (let r = 0; r < 200; r++) { round(20); await null; }
for (let i = 0; i < 4; i++) { round(300); refs.pop(); await null; std.gc(); }
const left = refs.filter((x) => x.deref() !== undefined).length;
if (sum !== (20000 + 200 * 20 + 4 * 300) * 5050) throw Error("sum " + sum);
if (left !== 0) throw Error(left + " of 201 objects are still there");
(typeof print === "function" ? print : console.log)("ok");
