/* The v flag reserves some characters inside a class; outside they are what they are with the u flag. */
import { assert, assertThrows } from "./assert.js";

for (const s of ["-", "a-b", "/", "&&", "!!", "##", "~~", "``", "--", "a,,b", "@@", "::", "==", "<<", ">>", ";;", "%%"]) {
    for (const flags of ["u", "v", "iv"]) {
        assert(new RegExp(s, flags).exec("x" + s + "y")[0], s);
        assert(new RegExp(`(?:${s.at(-1)})+$`, flags).test(s), true);
    }
}
assert(/\d{4}-\d{2}/v.exec("on 2024-05-01")[0], "2024-05");
for (const s of ["[a&&&b]", "[&&]", "[!!]", "[-a]", "[a-]", "[/]", "[(]", "[|]", "[~~]", "]", "}", "{", "a{1", "a{2,1}"])
    assertThrows(SyntaxError, () => new RegExp(s, "v"));
assert(/[\-\/\(]/v.test("-"), true);
assert(/[[a-c]&&b]/v.exec("ab")[0], "b");
assert(/[[a-c]--b]/v.exec("bc")[0], "c");
