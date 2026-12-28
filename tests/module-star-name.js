import { assert } from "./assert.js";
import * as self from "./module-star-name.js";
import { "*" as star, again, passed, space, "a*" as other } from "./module-star-name.js";

// "*" is a name like any other in the braces of an import or export, and not the namespace.
const v = 5;

export { v as "*", star as again, space as "a*" };
export { "*" as passed } from "./module-star-name.js";
export * as space from "./module-star-name.js";

assert(star, 5);
assert(again, 5);
assert(passed, 5);
assert(space === self);
assert(other === self);
assert(self["*"], 5);
assert(Object.keys(self).join(), "*,a*,again,passed,space");
// and the text is an ordinary key elsewhere
assert(Object.keys({ "*": 1, ["*"]: 2 }).join(), "*");
assert({ "*": 3 }["*"], 3);
