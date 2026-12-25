/* Symbol.dispose of an iterator gives undefined, whatever its return() gives; a return of null is none. */
import { assert, assertThrows } from "./assert.js";

const dispose = Iterator.prototype[Symbol.dispose];
let calls = 0;
assert(dispose.call({ return() { calls++; return 5; } }), undefined);
assert(dispose.call({ return: null }), undefined);
assert(dispose.call({}), undefined);
assert([][Symbol.iterator]()[Symbol.dispose](), undefined);
assert((function* () {})()[Symbol.dispose](), undefined);
assertThrows(TypeError, () => dispose.call({ return: 1 }));
assert(calls, 1);

const asyncDispose = Object.getPrototypeOf(Object.getPrototypeOf(async function* () {}.prototype))[Symbol.asyncDispose];
let count;
assert(await asyncDispose.call({ return: null }), undefined);
assert(await asyncDispose.call({ return(...a) { count = a.length; return 5; } }), undefined);
assert(count, 0);
