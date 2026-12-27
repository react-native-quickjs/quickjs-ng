import { assert } from "./assert.js";

/x/.exec("x");
assert("a".split(/$/).join("|"), "a");
assert(RegExp.input, "x");
assert("a-b".split(/-|$/).join("|"), "a|b");
assert(RegExp.input, "a-b");
assert(RegExp.lastMatch, "-");
