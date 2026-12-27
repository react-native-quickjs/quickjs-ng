import { assert } from "./assert.js";

// The first source makes the new array a slow one; what follows is not written into elements that it no longer has.
const source = Array(1000);
source.push("con");
for (const joined of [source.concat(["cat"]), source.concat("cat")]) {
    assert(joined.length, 1002);
    assert(0 in joined, false);
    assert(joined[0], undefined);
    assert(joined.join(""), "concat");
    assert(Object.keys(joined).join(), "1000,1001");
}
