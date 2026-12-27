import { assert } from "./assert.js";

// When a module fails that others wait for, its own promise is rejected first, then those of its importers.
const order = [], settled = [];
for (const name of ["fixture_tla_rejected_parent", "fixture_tla_rejected"])
    settled.push(import(`./${name}.js`).catch(() => order.push(name)));
// both wait for it before it fails
await import("./fixture_string_exports.js");
for (let i = 0; i < 20; i++) await null;
globalThis.rejectedLater ??= Promise.withResolvers();
globalThis.rejectedLater.reject(new Error("later"));
await Promise.all(settled);
assert(order.join(), "fixture_tla_rejected,fixture_tla_rejected_parent");
