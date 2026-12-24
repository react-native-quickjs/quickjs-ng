// A function with `try … finally` in a loop needs one control record more than one without the loop, not thousands.
import { assert } from "./assert.js";

let deep = 0;
function loop(n) { deep = n; for (let j = 0; j < 1; j++) { try { loop(n + 1); } finally { j++; } } }
function nested(n) { deep = n; for (let j = 0; j < 1; j++) { try { for (const k of [1]) { try { nested(n + k); } finally { j++; } } } finally { j++; } } }
function plain(n) { deep = n; try { plain(n + 1); } finally { n++; } }
function depth(f) { try { f(0); } catch (e) { assert(e instanceof RangeError); } return deep; }
const p = depth(plain);
assert(depth(loop) > p / 8, true, "loop");
assert(depth(nested) > p / 16, true, "nested");

// the records themselves: values and order through returns, breaks and throws
function order(kind) {
    const out = [];
    for (let i = 0; i < 3; i++) {
        try {
            try { out.push("t" + i); if (kind === 1 && i === 1) continue; if (kind === 2 && i === 1) break; if (kind === 3 && i === 1) throw 9; if (kind === 4 && i === 1) return out.join() + " r"; }
            finally { out.push("f" + i); for (const x of [1, 2]) { try { if (x === 1) continue; out.push(x); } finally { out.push("g"); } } }
        } catch (e) { out.push("c" + e); }
    }
    return out.join();
}
assert(order(0), "t0,f0,g,2,g,t1,f1,g,2,g,t2,f2,g,2,g");
assert(order(1), "t0,f0,g,2,g,t1,f1,g,2,g,t2,f2,g,2,g");
assert(order(2), "t0,f0,g,2,g,t1,f1,g,2,g");
assert(order(3), "t0,f0,g,2,g,t1,f1,g,2,g,c9,t2,f2,g,2,g");
assert(order(4), "t0,f0,g,2,g,t1 r");
