/*---
flags: [module]
---*/
// A frozen array is written with bjson.write (JS_WriteObject) as an ordinary one with the same elements, and comes back as an ordinary array.
import * as bjson from "qjs:bjson";

function check(c, what) { if (!c) throw new Error("frozen-arrays-saved: " + what); }
function bytes(a) { return String(new Uint8Array(bjson.write(a))); }
function back(a) { const b = bjson.write(a); return bjson.read(b, 0, b.byteLength); }

const makers = {
    empty: () => [], ints: () => [3, 1, 2], doubles: () => [1.5, -0, NaN], strings: () => ["b", "a" + 1, "\u4e2d"], mixed: () => [null, undefined, true, 10n, { x: 1 }, [1, [2]]],
    long: () => Array.from({ length: 1000 }, (_, i) => "s" + i), holey: () => [1, , 3],
};
for (const m in makers) {
    const plain = makers[m](), frozen = Object.freeze(makers[m]());
    check(bytes(frozen) === bytes(plain), "bytes of " + m);
    const r = back(frozen);
    check(Array.isArray(r) && !Object.isFrozen(r) && r.length === plain.length, "form of " + m);
    check(bytes(r) === bytes(plain), "values of " + m);
    r.push(1);
    r[0] = "new";
    check(r.length === plain.length + 1 && r[0] === "new", "the copy of " + m + " can be written");
    check(frozen.length === plain.length && Object.isFrozen(frozen), m + " after the write");
}
const inner = Object.freeze(["in", Object.freeze([1, 2])]), r = back({ inner, list: [inner] });
check(r.inner[0] === "in" && r.inner[1][1] === 2 && r.list[0][1].length === 2, "a frozen array inside");
