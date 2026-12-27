import { assert } from "./assert.js";

import * as ns from "./fixture_using_export.js";
assert(ns.log.join(), "body,second,first,second");
assert(ns.first.name, "first");
assert(ns.other.name, "second");
assert(ns.nothing, null);
assert(ns.read(), "first");
