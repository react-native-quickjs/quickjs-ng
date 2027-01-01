// A typed array, view or buffer that is made while another one has the only reference to their shape does not get the properties that the other one gets later.
import { assert } from "./assert.js";

let warm;
for (let i = 0; i < 5000; i++)      // the nursery opens when a program has made some objects
    warm = { i };
const make = {
    Float64Array: room => new Float64Array(room ?? new ArrayBuffer(16)),
    Int8Array: room => new Int8Array(room ?? new ArrayBuffer(16)),
    DataView: room => new DataView(room ?? new ArrayBuffer(16)),
    ArrayBuffer: room => room ? new ArrayBuffer(24, { maxByteLength: 32 }) : new ArrayBuffer(8),
};
for (const name in make) {
    const other = make[name](new ArrayBuffer(24, { maxByteLength: 32 })), list = [];
    for (let i = 0; i < 20; i++)
        list.push(make[name]());
    other.extra = name;
    other.more = { name };
    for (const v of list) {
        assert(!("extra" in v) && !("more" in v), true, name);
        v.own = 1;
        assert(Reflect.ownKeys(v).includes("own") && !Reflect.ownKeys(v).includes("extra"), true, name);
    }
    assert(other.extra === name && other.more.name === name && !("own" in other), true, name);
}
