// The second call of a function replaces its baseline program by an optimized one, which needs some stack. Where there is too little the function
// keeps the program it has: a call that fits deeper in the stack must fit here too, so no call may work after one with more stack failed.
// The failure needs a build in which the check of the caller and that of the lowering are at different addresses, such as one with a sanitizer.
// A release build makes a tail call there and passes without the fix.
import { assert } from "./assert.js";

const run = (src) => (0, eval)(src);
const source = "(function (a, b) { let o = { x: a + b }; try { if (a > b) throw o; o.y = a; } catch (e) { o.y = e; } return o.x; })";
const small = (a, b) => a + b;

// g is called under `depth` calls through Reflect.apply, and between them `other` ones through functions that take more of the stack or less
function below(depth, other, g) {
    if (depth > 0)
        return Reflect.apply(below, undefined, [depth - 1, other, g]);
    if (other > 0)
        return other & 1 ? [0].map(() => below(0, other - 1, g))[0] : +"a".replace(/a/, () => below(0, other - 1, g));
    return g(1, 2);
}

function fits(depth, other, g) {
    try {
        return below(depth, other, g) === 3;
    } catch (e) {
        assert(String(e).includes("stack"), true, String(e));
        return false;
    }
}

let worked = 0, failures = 0;
for (let other = 0; other < 4; other++) {
    // about the deepest call that fits
    let depth = 0;
    for (let step = 1 << 16; step > 0; step >>= 1) {
        if (fits(depth + step, other, small))
            depth += step;
    }
    assert(depth > 100, true);
    // from there up, over more than the 16 KB that the lowering wants
    let fitted = -1;
    for (let d = depth + 20; d > depth - 80; d--) {
        const g = run(source);
        assert(g(1, 2), 3);
        if (fits(d, other, g)) {
            worked++;
            if (fitted < 0)
                fitted = d;
        } else {
            failures++;
            // the way down is compiled, too, and needs more or less stack when other code of it takes over: only what fits again deeper there counts
            for (let i = 0; i < 3 && fitted >= 0; i++) {
                if (!fits(fitted, other, run(source)))
                    fitted = -1;
            }
            assert(fitted, -1, `fits at depth ${fitted} but not at ${d}`);
        }
        assert(g(1, 2), 3);
    }
}
assert(worked > 0 && failures > 0, true);
