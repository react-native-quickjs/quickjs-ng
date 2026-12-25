/* fixture_tla_star.js has no await and waits for a module that has one. Once
   it ran it is finished: a module that is loaded later, has an await itself
   and imports it must not wait for it again. */
import { assert } from "./assert.js";
import { sum } from "./fixture_tla_star.js";

let total;
import("./fixture_tla_late.js").then((m) => { total = m.total; });
for (let i = 0; i < 20; i++)
    await null;
assert(sum, 2);
assert(total, 3);
