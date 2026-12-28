// A collection that is asked for empties the list of the dead first, and with that finds garbage in cycles near them. It looks at so many objects around each
// suspect and at no more: the others lose their last reference when that garbage is freed. They have to be freed too, and once: a proxy, a plain object and an
// array, which wait for it in different ways.
// qjs --std -m tests/gc/last-holder.js, with QJS_GC_PIECES=20 QJS_GC_PIECES_CHECK=1: suspects are noticed from the start then.
import * as std from "qjs:std";
import * as os from "qjs:os";

const gc = std.gc;
let freed = 0;
const registry = new FinalizationRegistry(() => freed++), N = 1000, TURNS = 10;     // it takes 500 suspects for that search

function group(i) {
    const target = { i }, plain = { deep: { i } }, array = [{ i }];
    registry.register(target, 0);
    registry.register(plain.deep, 0);
    registry.register(array[0], 0);
    const a = { near: Array.from({ length: 40 }, () => ({})), far: { proxy: new Proxy(target, {}), plain, array } };
    a.b = { a };
    return { a };                                   // the only way to the cycle from outside: it dies by its count
}

for (let turn = 0; turn < TURNS; turn++) {
    let holders = Array.from({ length: N }, (_, i) => group(i));
    gc();                                           // all of it is old now, and counted
    if (holders.some((h, i) => h.a.far.proxy.i !== i || h.a.far.plain.deep.i !== i || h.a.far.array[0].i !== i))
        throw new Error("something that is in use has changed");
    gc();                                           // the cache of lookups is empty: what it held would bring another round, which hides the fault
    holders = null;
    gc();
    const other = Array.from({ length: N }, (_, i) => ({ deep: { i }, i }));    // takes the blocks that are free
    gc();
    if (other.some((o, i) => o.i !== i || o.deep.i !== i))
        throw new Error("the memory of something that is in use was freed");
    await null;
}
gc();
await new Promise((resolve) => os.setTimeout(resolve, 0));
if (freed !== TURNS * N * 3)
    throw new Error(freed + " of " + TURNS * N * 3 + " objects were freed");
console.log("ok");
