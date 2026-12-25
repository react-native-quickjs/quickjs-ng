// The engine makes many of its functions when they are first asked for. Code saved after all of them were made is put in place in a run
// where they are not made yet, and that must not show.
function keysOf(o) {
    return Object.keys(o).length + (Object.isFrozen(o) ? 100 : 0);
}
function kind(v) {
    return Object.prototype.toString.call(v) + (v.hasOwnProperty("a") ? "+" : "-");
}
function total(n) {
    let s = 0, t = "";
    for (let i = 0; i < n; i++) {
        s += keysOf(i & 1 ? { a: i } : { a: i, b: 1 });
        if (i % 500 === 0)
            t += kind({ a: i }) + kind([i]);
    }
    return s + t;
}
function names(o) {
    return Object.getOwnPropertyNames(o).map(k => {
        const d = Object.getOwnPropertyDescriptor(o, k);
        return k + (d.writable ? "w" : "") + (d.enumerable ? "e" : "") + (d.configurable ? "c" : "") + (d.get ? "g" : "");
    }).join();
}
let first = total(2000);
for (let i = 0; i < 40; i++)
    if (total(2000) !== first)
        throw Error("another result");
print(first);
// these are asked for only here, long after the code above was put in place
print(Object.isSealed({}), Object.isExtensible({}), Object.seal({ a: 1 }).a, Object.is(NaN, NaN), ({}).valueOf() !== null);
print(names(Object));
print(names(Object.prototype));
Object.isFrozen = () => true;
print(keysOf({ a: 1 }), total(3).slice(0, 3));
delete Object.keys;
try { keysOf({}); print("no error"); } catch (e) { print(e instanceof TypeError); }
