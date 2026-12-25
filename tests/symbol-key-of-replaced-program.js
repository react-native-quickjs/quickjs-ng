// The program that a function has for its first calls keeps shapes with symbol keys: when it is replaced, a symbol that only they name is freed once.
import { assert } from "./assert.js";

const indirectEval = eval;
for (let k = 0; k < 40; k++) {
    const calls = 25 + k;
    const sum = indirectEval(`(function () {
        function f() { const s = Symbol("q"), o = {}; o[s] = 1; o.z = 2; delete o[s]; return o.z + o.z; }
        let sum = 0;
        for (let i = 0; i < ${calls}; i++) sum += f();
        return sum;
    })()`);
    assert(sum, 4 * calls);
}

// names made after that are found again, each by its own
const o = {};
for (let i = 0; i < 5000; i++) o["later" + i] = i;
for (let i = 0; i < 5000; i++) assert(o["la" + "ter" + i], i);
