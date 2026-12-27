import { assert, assertThrows } from "./assert.js";

const values = (set) => [...set].join();

// keys() of the argument, and the read of next, come before the elements for union and symmetricDifference and after them for difference
for (const where of ["keys", "next"]) {
    for (const [method, expected] of [["union", "42,7"], ["symmetricDifference", "42,7"], ["difference", "1,2,3"]]) {
        const set = new Set([1, 2, 3]);
        const change = () => { set.clear(); set.add(42); };
        const other = {
            size: 1,
            has() { throw new Error("has"); },
            keys() {
                if (where === "keys")
                    change();
                let i = 0;
                const next = () => ({ done: i++ === 1, value: 7 });
                return { get next() { if (where === "next") change(); return next; } };
            },
        };
        assert(values(set[method](other)), expected);
        assert(values(set), "42");
    }
}

// what `has` does to the set does not change what the result started with
const set = new Set([1, 2, 3]);
const seen = [];
const result = set.difference({ size: 9, keys() {}, has(x) { seen.push(x); if (x === 1) { set.delete(2); set.add(4); } return x === 1; } });
assert(values(result), "2,3");
assert(seen.join(), "1,3,4");

// the size is the one that the argument says
class Sized extends Set { get size() { return 0; } }
assert(new Set([1]).isSubsetOf(new Sized([1])), false);
assert(new Set([1]).union({ size: -0.5, has() {}, keys: () => [].values() }).size, 1);
assertThrows(RangeError, () => new Set().union({ size: -1, has() {}, keys() {} }));
assertThrows(TypeError, () => new Set().union({ size: NaN, has() {}, keys() {} }));
assertThrows(TypeError, () => new Set().union("text"));

const add = Set.prototype.add;
Set.prototype.add = () => { throw new Error("add"); };
assert(values(new Set().difference(new Set())), "");
Set.prototype.add = add;
