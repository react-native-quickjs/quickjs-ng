// A name that `with` found and that is gone when strict code assigns to it is an error, also where the object inherits from a typed array.
import { assert } from "./assert.js";

const run = new Function("env", "with (env) { return (function () { 'use strict'; try { NaN = (delete env.NaN, 0); } catch (e) { return e.name; } })(); }");
for (const proto of [new Int32Array(10), new BigInt64Array(1), {}]) {
    const env = Object.create(proto, { NaN: { value: 1, configurable: true, writable: true } });
    assert(run(env), "ReferenceError");
    assert(Object.hasOwn(env, "NaN"), false);
}
