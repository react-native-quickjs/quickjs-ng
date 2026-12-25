/* return() of an async generator with a promise that is rejected, while it is in yield*: the inner iterator gets a throw(). */
import { assert } from "./assert.js";

const outer = async function* (o) { yield* o; };
const attempt = async (f) => { try { const r = await f(); return `${r.value},${r.done}`; } catch (e) { return e instanceof Error ? e.name : `threw ${e}`; } };
const log = [];

async function* inner() {
    try {
        yield 1;
    } catch (e) {
        log.push("inner caught " + e);
        yield 2;
    } finally {
        log.push("inner ends");
    }
}
let g = outer(inner());
await g.next();
assert(await attempt(() => g.return(Promise.reject("no"))), "2,false");
assert(await attempt(() => g.return(7)), "7,true");
assert(log.join(), "inner caught no,inner ends");

/* no throw(): the iterator is closed, which is a TypeError */
log.length = 0;
g = outer({ [Symbol.asyncIterator]() { return this; }, next() { return { value: 1, done: false }; }, return(...a) { log.push("return" + a.length); return {}; } });
await g.next();
assert(await attempt(() => g.return(Promise.reject("no"))), "TypeError");
assert(log.join(), "return0");
g = outer([1, 2]);
await g.next();
assert(await attempt(() => g.return(Promise.reject("no"))), "TypeError");

/* a plain yield throws the reason where it stands */
g = (async function* () { try { yield 1; } catch (e) { yield "caught " + e; } })();
await g.next();
assert(await attempt(() => g.return(Promise.reject("no"))), "caught no,false");

/* an error of return() itself is no throw() */
log.length = 0;
g = outer({ [Symbol.asyncIterator]() { return this; }, next() { return { value: 1, done: false }; }, return() { throw "return"; }, throw() { log.push("throw"); return {}; } });
await g.next();
assert(await attempt(() => g.return(1)), "threw return");
assert(log.length, 0);
