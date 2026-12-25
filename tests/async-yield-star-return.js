/* yield* in an async generator hands on the value of a finished return() as it is, and waits for the value when the iterator has no return(). */
import { assert } from "./assert.js";

const inner = Promise.resolve(3);
const iterator = (ret) => ({ [Symbol.asyncIterator]() { return this; }, next() { return { value: 1, done: false }; }, return: ret });
const outer = async function* (o) { yield* o; };

let g = outer(iterator(() => ({ value: inner, done: true })));
await g.next();
let r = await g.return(7);
assert(r.done, true);
assert(r.value, inner);

g = outer(iterator(undefined));
await g.next();
r = await g.return(Promise.resolve(7));
assert(r.done, true);
assert(r.value, 7);

g = outer(iterator(() => ({ value: 5, done: false })));
await g.next();
r = await g.return(7);
assert(r.done, false);
assert(r.value, 5);
