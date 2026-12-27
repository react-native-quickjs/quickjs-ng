// The digits of a second's fraction after the third do not count, however many there are.
import { assert } from "./assert.js";

const at = Date.UTC(2010, 10, 25, 22, 2, 30, 999);
for (let n = 3; n < 40; n++) {
    assert(Date.parse(`2010-11-25T22:02:30.${'9'.repeat(n)}Z`), at);
    assert(Date.parse(`2010-11-25T22:02:30.${'9'.repeat(n)}+01:00`), at - 3600000);
}
assert(Date.parse('2010-11-25T22:02:30.9999999999x'), NaN);
