import { assert } from "./assert.js";
import * as self from "./module-same-binding-twice.js";
import { value, space } from "./module-same-binding-twice.js";
import * as original from "./fixture_string_exports.js";
import { renamed, read } from "./fixture_same_binding_imported.js";

// A name that comes over two ways is not ambiguous when both lead to the same variable or namespace: exporting an import is exporting from its module.
export * from "./fixture_same_binding.js";
export * from "./fixture_same_binding_imported.js";

assert(value, 1);
assert(renamed, 1);
assert(read().join(), "1,1");
assert(space, original);
assert(self.space, original);
assert(Object.keys(self).join(), "read,renamed,space,value");
