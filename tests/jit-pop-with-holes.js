// The last element of an array that has a hole elsewhere is taken off, and read with at(-1), by compiled code; a hole at the end is looked up.
function check(a, b, what) {
    if (a !== b)
        throw Error(what + ": " + String(a) + " instead of " + String(b));
}
const last = (a) => a.pop(), end = (a) => a.at(-1);

const a = [];
a[1] = "x";                     // a hole at 0
for (let i = 0; i < 20000; i++) {
    a[1] = i;
    check(end(a), i, "at");
    check(last(a), i, "pop");
    check(a.length, 1, "length");
    check(0 in a, false, "the hole stays");
}
check(last(a), undefined, "the hole itself");
check(a.length, 0, "empty");
check(last(a), undefined, "of an empty array");
check(end(a), undefined, "at of an empty array");

// what the prototype has at the place of the hole
const b = [1, , 3];
Array.prototype[1] = "proto";
check(last(b), 3, "before the hole");
check(end(b), "proto", "at sees the prototype");
check(last(b), "proto", "pop sees the prototype");
check(b.length, 1, "length after it");
delete Array.prototype[1];
check(last(b), 1, "the first");

// an array that must not change
const c = Object.freeze([1, , 3]);
let thrown = 0;
for (let i = 0; i < 100; i++)
    try { last(c); } catch (e) { thrown += e instanceof TypeError; }
check(thrown, 100, "frozen");
check(c.length, 3, "frozen length");

// objects are let go of
let held = [];
held[1] = {};
const ref = new WeakRef(held[1]);
last(held);
check(held.length, 1, "taken off");
check(typeof ref.deref(), "object", "alive until the job ends");
