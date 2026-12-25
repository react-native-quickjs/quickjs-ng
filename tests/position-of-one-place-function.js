/* A function whose code has a single position reports that position, column
   included. */
import { assert } from "./assert.js";

const src = "class B { constructor(x) { return x; } }\n     class D extends B { x = 1; }\nnew D(Object.preventExtensions({}));";
let stack = "";
try { (0, eval)(src); } catch (e) { stack = e.stack; }
assert(/:2:26\b/.test(stack));
assert(!/:2:1\b/.test(stack));
