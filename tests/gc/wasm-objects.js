// Code of WebAssembly names its structs and arrays without counting them, and a search in pieces does not know that. So once a program has made one, garbage in
// cycles is found by collections in one stop: they come, they end, and they find it. Until then a program that has WebAssembly is like any other.
// qjs --std -m tests/gc/wasm-objects.js
import * as std from "qjs:std";

// (type 0 (struct (field i32))) (func (export "m") (result (ref null 0)) (struct.new_default 0))
const bytes = [0, 0x61, 0x73, 0x6d, 1, 0, 0, 0, 1, 10, 2, 0x5f, 1, 0x7f, 0, 0x60, 0, 1, 0x63, 0, 3, 2, 1, 1, 7, 5, 1, 1, 0x6d, 0, 0, 10, 7, 1, 5, 0, 0xfb, 1, 0, 0x0b];
const code = Uint8Array.from(bytes), ring = [], live = [];
const garbage = (n) => {
    let last;
    for (let i = 0; i < n; i++) {
        const a = { i }, b = { a, text: "" + i };
        a.b = b;
        last = ring[i % 20000] = a;                     // long enough to leave the nursery
    }
    return new WeakRef(last);
};
if (typeof WebAssembly === "object" && WebAssembly.validate(code)) {
    const { m } = new WebAssembly.Instance(new WebAssembly.Module(code)).exports;
    for (let round = 0; round < 4; round++) {
        const w = garbage(400000);
        ring.length = 0;
        live.push(m(), m());                            // from the first round on; the second one begins with suspects that were noticed
        garbage(1);
        ring.length = 0;
        await 0;                                        // a WeakRef keeps its target until the end of the job
        std.gc();
        if (w.deref() !== undefined)
            throw new Error("the garbage of round " + round + " is still there");
    }
    if (live.length !== 8 || live.some((o) => typeof o !== "object" || o === null || !(o instanceof Object) && Object.getPrototypeOf(o) !== null))
        throw new Error("the structs are not what they were");
}
console.log("ok");
