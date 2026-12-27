import * as ns from "./namespace-prototype-store.js";
import { assert, assertThrows } from "./assert.js";

export let known = 1;

/* a module namespace refuses every store, also one through an object that inherits from it */
const o = Object.create(ns);
assertThrows(TypeError, () => { o.known = 2; });
assertThrows(TypeError, () => { o.unknown = 2; });
assert(Reflect.set(o, "unknown", 2), false);
assert(Object.keys(o).length, 0);
assert(known, 1);

/* the attributes of an import are all read before one is refused */
const read = [];
const attributes = { get a() { read.push("a"); return 1; }, get b() { read.push("b"); return "x"; } };
let error;
try { await import("./assert.js", { with: attributes }); } catch (e) { error = e; }
assert(error instanceof TypeError);
assert(read.join(), "a,b");

/* the disposal of an async iterator asks no species and no then of the program's */
{
    const proto = Object.getPrototypeOf(Object.getPrototypeOf(Object.getPrototypeOf((async function* () {})())));
    let asked = 0;
    const then = Promise.prototype.then;
    const iterator = { __proto__: proto, return() { return {}; } };
    Promise.prototype.then = function (...args) { asked++; return then.apply(this, args); };
    const promise = iterator[Symbol.asyncDispose]();
    Promise.prototype.then = then;
    assert(asked, 0);
    assert(await promise, undefined);
}
