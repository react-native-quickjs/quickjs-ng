// A sort takes few calls of the comparator when the elements are mostly in order, is stable, and keeps every element whatever the comparator does.
import { assert } from "./assert.js";

let calls = 0, seed = 1;
const rnd = n => (seed = (Math.imul(seed, 1103515245) + 12345) >>> 0, (seed >>> 8) % n);
const byKey = (a, b) => { calls++; return a.k - b.k; };
function sorted(keys) {
    const a = keys.map((k, i) => ({ k, i })), b = a.slice();
    calls = 0;
    b.sort(byKey);
    for (let i = 1; i < b.length; i++)
        assert(b[i - 1].k < b[i].k || (b[i - 1].k === b[i].k && b[i - 1].i < b[i].i));
    assert(new Set(b).size, a.length);
    return calls;
}
const up = Array.from({ length: 1000 }, (_, i) => i);
assert(sorted(up), 999);
assert(sorted(up.map(i => -i)), 999);
assert(sorted([...up, ...up]) < 5000);
assert(sorted([...up, 500, 3, 998]) < 1500);
for (let i = 0; i < 300; i++) {
    const n = rnd(400), m = 1 + rnd(50);
    sorted(up.slice(0, n).map(k => i % 3 ? rnd(m) : (k % m) + rnd(3)));
}

for (let i = 0; i < 200; i++) {
    const a = up.slice(0, rnd(500)), same = b => b.length === a.length && new Set(b).size === a.length;
    assert(same(a.slice().sort(() => rnd(3) - 1)));
    const b = a.map(() => rnd(1000)), c = b.map(k => ({ k })), all = new Set(c);
    let left = rnd(a.length * 5 + 1);
    try { c.sort((x, y) => { if (left-- === 0) throw 1; return x.k - y.k; }); } catch (e) { assert(e, 1); }
    assert(c.length === all.size && c.every(x => all.has(x)));
}
const holes = [3, , 1, undefined, 2];
holes.sort((a, b) => a - b);
assert(holes.length === 5 && holes.slice(0, 3).join() === "1,2,3" && 3 in holes && !(4 in holes));

// what comparators are often made of
for (const [s, v] of [["12.5px", 12.5], ["007", 7], ["12.", 12], ["1.2.3", 1.2], ["1e3", 1000], ["1.5E2x", 150], ["0x10", 0], ["1_000", 1], ["", NaN],
                      ["4294967296", 4294967296], ["9007199254740993", 9007199254740992], ["0.30000000000000004", 0.30000000000000004], [" 5", 5], ["-0", -0]])
    assert(Object.is(parseFloat(s), v));
for (const n of [1, 2, 7, 8, 9, 10, 20]) {
    const parts = up.slice(0, n).map(String), r = parts.join(" ").split(" ");
    assert(r.length === n && r.join() === parts.join());
    r.push("more");
    assert(r[n], "more");
}
assert(["a" < "b", "b" <= "a", "a€" > "a", "" >= "", "ab" < "a"].join(), "true,false,true,true,false");
