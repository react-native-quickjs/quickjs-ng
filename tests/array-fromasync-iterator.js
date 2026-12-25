/* Array.fromAsync closes its iterator only when it leaves it before the end, waits for that, and reads next() once. */
import { assert } from "./assert.js";

const log = [];
const iterator = (symbol, last, more = {}) => {
    let n = 0;
    const o = {
        [symbol]() { return this; },
        get next() { log.push("get next"); return () => ({ value: ++n, done: n > last }); },
        return() { log.push("return"); return {}; },
    };
    return Object.defineProperties(o, Object.getOwnPropertyDescriptors(more));
};
const attempt = async (...a) => {
    log.length = 0;
    try { log.push("[" + await Array.fromAsync(...a) + "]"); } catch (e) { log.push(e instanceof Error ? e.name : e); }
    return log.join();
};

for (const symbol of [Symbol.iterator, Symbol.asyncIterator]) {
    assert(await attempt(iterator(symbol, 2)), "get next,[1,2]");
    assert(await attempt(iterator(symbol, 2), (x) => x * 2), "get next,[2,4]");
    assert(await attempt(iterator(symbol, 2), () => { throw "map"; }), "get next,return,map");
    assert(await attempt(iterator(symbol, 2), () => Promise.reject("map")), "get next,return,map");
    assert(await attempt(iterator(symbol, 2, { return() { throw "return"; } }), () => { throw "map"; }), "get next,map");
    assert(await attempt(iterator(symbol, 2, { next() { throw "next"; } })), "next");
    assert(await attempt(iterator(symbol, 2, { next() { return 1; } })), "TypeError");
    assert(await attempt(iterator(symbol, 2, { [symbol]() { return 1; } })), "TypeError");
}
async function* source() { try { yield 1; } finally { await 0; log.push("cleaned"); } }
assert(await attempt(source(), () => { throw "map"; }), "cleaned,map");
assert(await attempt([Promise.resolve(1), 2]), "[1,2]");

/* what is not iterable */
assert(await attempt({ length: 1.5, 0: Promise.resolve(3), 1: 4 }), "[3]");
assert(await attempt({ length: -1, 0: 3 }), "[]");
assert(await attempt({ length: NaN }), "[]");
assert(await attempt({ length: Infinity }), "RangeError");

/* `this` is used when it is a constructor */
class List { constructor(...a) { this.args = a.length; } }
assert((await Array.fromAsync.call(List, [1])).args, 0);
assert((await Array.fromAsync.call(List, { length: 1 })).args, 1);
assert(Array.isArray(await Array.fromAsync.call(() => {}, [1])), true);
