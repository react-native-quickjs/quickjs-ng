// every, some, forEach, map and filter enter a compiled callback directly and
// append map/filter results to a fresh fast array directly. The results must
// equal the generic algorithm's when the callback changes the array, the array
// has holes, a species constructor makes the result, or the callback throws.

function check(cond, what) {
    if (!cond)
        throw new Error("array-callback-loop: " + what);
}
function same(a, b) {
    return JSON.stringify(a) === JSON.stringify(b);
}

// warm the callbacks so a profiled build compiles them
const base = [];
for (let i = 0; i < 64; i++)
    base.push(i);
const double = x => x * 2;
const even = x => (x & 1) === 0;
let sink = 0;
for (let r = 0; r < 200; r++) {
    sink += base.map(double).length + base.filter(even).length;
    base.forEach(x => { sink += x; });
}

check(same([1, 2, 3].map(double), [2, 4, 6]), "map");
check(same([1, 2, 3, 4].filter(even), [2, 4]), "filter");
check([2, 4].every(even) && ![2, 3].every(even), "every");
check([1, 2].some(even) && ![1, 3].some(even), "some");

// all three arguments, and thisArg
{
    const seen = [];
    const a = [5, 6];
    a.forEach(function (v, i, arr) { seen.push([v, i, arr === a, this.t]); }, { t: 1 });
    check(same(seen, [[5, 0, true, 1], [6, 1, true, 1]]), "arguments " + JSON.stringify(seen));
}

// the callback appends: the length was read before the loop
{
    const a = [1, 2, 3];
    const out = a.map(x => { a.push(x); return x; });
    check(same(out, [1, 2, 3]) && a.length === 6, "push during map");
}

// the callback shrinks the array: later indexes are absent and skipped
{
    const a = [1, 2, 3, 4];
    const seen = [];
    const out = a.map(x => { seen.push(x); a.length = 2; return x * 10; });
    check(same(seen, [1, 2]) && out.length === 4 && !(2 in out) && !(3 in out), "shrink during map");
}

// holes are skipped; map keeps them as holes
{
    const a = [1, , 3];
    const seen = [];
    const out = a.map(x => { seen.push(x); return x; });
    check(same(seen, [1, 3]) && out.length === 3 && !(1 in out) && out[2] === 3, "holes in map");
    check(same(a.filter(() => true), [1, 3]), "holes in filter");
}

// the callback replaces a later element: the new value is seen
{
    const a = [1, 2, 3];
    const seen = [];
    a.forEach((x, i) => { seen.push(x); if (i === 0) a[2] = 30; });
    check(same(seen, [1, 2, 30]), "store during forEach");
}

// the callback turns the array into a slow one
{
    const a = [1, 2, 3];
    const out = a.map((x, i) => { if (i === 0) Object.defineProperty(a, 2, { get() { return 99; } }); return x; });
    check(same(out, [1, 2, 99]), "accessor added during map");
}

// a species constructor makes the result
{
    class MyArray extends Array {}
    const a = MyArray.from([1, 2, 3]);
    const m = a.map(double);
    const f = a.filter(even);
    check(m instanceof MyArray && same(Array.from(m), [2, 4, 6]), "species map");
    check(f instanceof MyArray && same(Array.from(f), [2]), "species filter");
}

// a frozen-length species result rejects the append with a TypeError
{
    const a = [1, 2];
    a.constructor = { [Symbol.species]: function (n) { const r = []; Object.defineProperty(r, "length", { writable: false }); return r; } };
    let threw = false;
    try { a.filter(() => true); } catch (e) { threw = e instanceof TypeError; }
    check(threw, "non-writable length");
}

// an exception from the callback propagates and the loop stops
{
    let calls = 0;
    let caught = null;
    try {
        [1, 2, 3].map(x => { calls++; if (x === 2) throw new Error("boom"); return x; });
    } catch (e) {
        caught = e.message;
    }
    check(caught === "boom" && calls === 2, "throw from callback");
}

// array-likes, strings boxed as objects, and non-callable callbacks
{
    const like = { length: 2, 0: "a", 1: "b" };
    check(same(Array.prototype.map.call(like, x => x + x), ["aa", "bb"]), "array-like");
    check(same(Array.prototype.filter.call("abc", c => c !== "b"), ["a", "c"]), "string");
    let threw = false;
    try { [1].map(null); } catch (e) { threw = e instanceof TypeError; }
    check(threw, "non-callable");
}

// a callback with more parameters than the three passed sees undefined
{
    const out = [1].map((v, i, a, extra) => extra === undefined);
    check(same(out, [true]), "extra parameter");
}

// objects in the result keep their references
{
    const objs = [];
    for (let i = 0; i < 100; i++)
        objs.push({ i });
    const copies = objs.map(o => ({ ...o, k: o.i * 2 }));
    const kept = copies.filter(o => o.i % 2 === 0);
    check(kept.length === 50 && kept[10].k === 40 && kept[10].i === 20, "objects");
}

check(sink > 0, "sink");
if (typeof print === "function")
    print("ok");
