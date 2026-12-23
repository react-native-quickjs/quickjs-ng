/* A parser that reads ahead and meets what it cannot read there (a quote in a regexp that it takes for a division) goes on without an error. That error does
   not show up later, as that of another source. */
import { assert } from "./assert.js";

const run = (src) => (0, eval)(src);
run("[function () { if (a) /'/.test(b); }]");
run("(x = function () { if (a) /'/.test(b); })");
let e;
try { run("(function (1) {})"); } catch (x) { e = x; }
assert(e.message, "missing formal parameter");
assert(/:1:12/.test(e.stack), true);
