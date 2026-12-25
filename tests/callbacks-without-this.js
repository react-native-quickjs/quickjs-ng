/* The callback of groupBy and of queueMicrotask has no `this`. */
import { assert } from "./assert.js";

const seen = [];
const f = function () { "use strict"; seen.push(this); return 1; };
Object.groupBy([1], f);
Map.groupBy([1], f);
if (typeof queueMicrotask === "function") {
    queueMicrotask(f);
    await 0;
    await 0;
    assert(seen.length, 3);
}
for (const x of seen)
    assert(x, undefined);
