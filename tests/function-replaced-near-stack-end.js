// The second call of a function replaces its baseline program by an optimized one, which needs some stack. Where there is too little the function
// keeps the program it has: a call that fits deeper in the stack must fit here too, so no call may work after one with more stack failed.
// The failure needs a build in which the check of the caller and that of the lowering are at different addresses, such as one with a sanitizer.
// A release build makes a tail call there and passes without the fix.
import { assert } from "./assert.js";

const run = (src) => (0, eval)(src);
const source = "(function (a, b) { let o = { x: a + b }; try { if (a > b) throw o; o.y = a; } catch (e) { o.y = e; } return o.x; })";
const most = 4000;

// a function with n parameters after g, which have their place in the frame though no call passes them; it is optimized, and calls g
function frame(n) {
    const f = run(`(function (g${Array.from({ length: n }, (_, i) => ", p" + i).join("")}) { return g(1, 2); })`);
    for (let i = 0; i < 3; i++)
        f(() => 0);
    return f;
}

function below(depth, f, g) {
    return depth === 0 ? Reflect.apply(f, undefined, [g]) : Reflect.apply(below, undefined, [depth - 1, f, g]);
}

function fits(depth, f, g) {
    try {
        return below(depth, f, g) === 3;
    } catch (e) {
        assert(String(e).includes("stack"), true, String(e));
        return false;
    }
}

// a depth with little more than the room for the largest frame
const largest = frame(most), small = (a, b) => a + b;
let depth = 0;
for (let step = 1 << 16; step > 0; step >>= 1) {
    if (fits(depth + step, largest, small))
        depth += step;
}
assert(depth > 0, true);

let failed = -1, worked = 0;
// the lowering wants 16 KB, the room of 2048 parameters; the failure can be 16 bytes wide
for (let n = 1400; n < 2400; n += 2) {
    const f = frame(n), g = run(source);
    assert(g(1, 2), 3);
    if (!fits(depth, f, g)) {
        if (failed < 0)
            failed = n;
    } else {
        worked++;
        // the way down is compiled, too, and needs more or less stack when other code of it takes over: only what fails again there counts
        for (let i = 0; i < 3 && failed >= 0; i++) {
            if (fits(depth, frame(failed), run(source)))
                failed = -1;
        }
        assert(failed, -1, `fits under a frame of ${n} parameters but not under one of ${failed}`);
    }
    assert(g(1, 2), 3);
}
assert(worked > 0, true);
