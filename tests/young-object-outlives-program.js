// An object just made, by a literal or by adding properties, keeps its shape when the program of the function that made it is replaced.
import { assert } from "./assert.js";

const run = globalThis.eval;

// The first object that `make` makes is garbage before the others are made, and the calls that replace its program make nothing: only the
// program had the shape of b to f.
function objects(make, use) {
    return `(function () {
        function make(i) { if (i > 5) return null; ${make} }
        function churn() {
            var n = 0, junk, k;
            for (k = 0; k < 30000; k++) {
                junk = { ["p" + (k & 1023)]: k, ["q" + (k & 511)]: k };
                n += junk["p" + (k & 1023)] === k ? 1 : 0;
            }
            return n;
        }
        make(0);
        var n = churn(), b = make(1), c = make(2), d = make(3), e = make(4), f = make(5);
        make(6); make(7);
        n += churn();
        return [b, c, d, e, f].map(${use}).join() + " " + n;
    })()`;
}

for (let r = 0; r < 4; r++) {
    assert(run(objects(`return { lit_x${r}: i, lit_y${r}: i + 1 };`, `o => o.lit_x${r} + o.lit_y${r} + Object.keys(o).length`)),
           "5,7,9,11,13 60000");
    assert(run(objects(`var o = {}; o.add_x${r} = i; o.add_y${r} = i + 1; return o;`, `o => o.add_x${r} + o.add_y${r} + Object.keys(o).length`)),
           "5,7,9,11,13 60000");
}
