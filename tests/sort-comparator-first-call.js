/* The first sort with a comparator that was never called gives what every later one gives, whatever the comparator is and does. */
import { assert } from "./assert.js";

const numbers = () => Array.from({ length: 50 }, (_, i) => (i * 37) % 50 - 20 + (i % 3) / 4);
const expected = (sign) => { /* without a comparator that a sort could know */
    const a = numbers();
    for (let i = 1; i < a.length; i++)
        for (let j = i; j > 0 && sign * (a[j - 1] - a[j]) > 0; j--) [a[j - 1], a[j]] = [a[j], a[j - 1]];
    return a.join();
};
const fresh = (body) => (0, eval)("(" + body + ")");

for (let round = 0; round < 3; round++) {
    const up = fresh("(a, b) => a - b"), down = fresh("function (a, b) { return b - a; }");
    for (let i = 0; i < 3; i++) {
        assert(numbers().sort(up).join(), expected(1));
        assert(numbers().sort(down).join(), expected(-1));
    }
}
/* used by hand before: once, and twice */
for (let calls = 0; calls < 3; calls++) {
    const f = fresh("(a, b) => a - b");
    for (let i = 0; i < calls; i++) assert(f(5, 3), 2);
    assert(numbers().sort(f).join(), expected(1));
    assert(f(5, 3), 2);
}
/* short arrays, values that are no numbers, holes, undefined */
for (const [a, r] of [[[], ""], [[1], "1"], [[2, 1], "1,2"], [[3, 1, 2], "1,2,3"], [["10", 9, "8"], "8,9,10"], [[3, , 1, undefined, 2], "1,2,3,,"],
                      [[{ valueOf: () => 5 }, 4, 3], "3,4,[object Object]"]])
    assert(a.sort(fresh("(a, b) => a - b")).join(), r);
assert([3n, 1n, 2n].sort(fresh("(a, b) => a < b ? -1 : 1")).join(), "1,2,3");

/* a comparator that sorts with itself while it runs, throws, or changes the array */
globalThis.selfSort = fresh("function (a, b) { if (sortDepth < 3) { sortDepth++; [3, 1, 2].sort(selfSort); sortDepth--; } return a - b; }");
globalThis.sortDepth = 0;
assert([4, 2, 9, 1].sort(selfSort).join(), "1,2,4,9");
let caught = 0;
const thrower = fresh("(a, b) => { throw new RangeError('no order'); }");
for (let i = 0; i < 3; i++) try { [3, 1, 2].sort(thrower); } catch (e) { caught += e instanceof RangeError; }
assert(caught, 3);
const c = [5, 4, 3, 2, 1];
globalThis.sortedArray = c;
c.sort(fresh("(a, b) => { sortedArray.length = 0; return a - b; }"));
assert(c.join(), "1,2,3,4,5");
/* a comparator nobody calls stays as it was, and has its own text */
const idle = fresh("(a, b) => a - b");
[1].sort(idle); [].sort(idle);
assert(idle.toString(), "(a, b) => a - b");
assert(idle(1, 2), -1);
