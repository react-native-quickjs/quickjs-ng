/* for-in over an array with a hole does not list the index of the hole when
   a prototype has a property there that is not enumerable. */
import { assert } from "./assert.js";

const keys = (o) => { const r = []; for (const k in o) r.push(k); return r.join(); };
const hidden = [{ value: 5, configurable: true }, { get() { return 5; }, configurable: true }];

for (const proto of [() => [], () => [, , , ,], () => ({}), () => Object.create([])]) {
    for (const desc of hidden) {
        const p = Object.defineProperty(proto(), 1, desc);
        for (let i = 0; i < 4; i++) {
            const a = Object.setPrototypeOf([1, , 2], p);
            assert(a[1], 5);
            assert(keys(a), "0,2");
            assert(keys(Object.setPrototypeOf(new Array(3), p)), "");
            assert(keys(Object.setPrototypeOf([1, 2, 3], p)), "0,1,2");
        }
        Object.defineProperty(p, 1, { enumerable: true });
        assert(keys(Object.setPrototypeOf([1, , 2], p)), "0,2,1");
    }
}
const seen = [], a = [1, 2, 3, 4];
for (const k in a) { seen.push(k); delete a[2]; a.length = 3; a[1] = 9; }
assert(seen.join(), "0,1");
assert(keys(new Int8Array(2)), "0,1");
assert(keys((function () { return arguments; })(1, 2)), "0,1");
