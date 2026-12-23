import { assert } from "./assert.js";

// An error that rejects the promise of import(), and one thrown by a name that a class or an object computes, name the line of the import and of the name.
const line = (e, name) => +e.stack.split("\n").find((l) => l.includes(`at ${name} `)).match(/:(\d+):\d+\)?$/)[1];
const failed = (f) => { try { f(); } catch (e) { return e; } };

const awaits = async (options) => {
    let a = 1;
    await import("./assert.js", options);
    return a;
};
const returns = (name) => {
    let a = 1;
    return import(name);
};
const computed = (name) => {
    let a = 1;
    return {
        [name]() {},
    };
};
const first = line(failed(function start() { null.x; }), "start"); // the line of this statement
const caught = (p) => p.then(() => undefined, (e) => e);

for (let i = 0; i < 3; i++) {
    assert(line(await caught(awaits({ with: 1 })), "awaits") - first, -13);
    assert(line(await caught(returns(Symbol())), "returns") - first, -8);
    const at = line(failed(() => computed({ toString() { throw new Error("name"); } })), "computed") - first;
    assert(at >= -6 && at <= -2);
}
