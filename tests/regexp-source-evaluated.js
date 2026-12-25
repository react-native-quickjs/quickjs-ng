/* The text of a regular expression can be evaluated again. */
import { assert } from "./assert.js";

for (const [c, want] of [["\n", "\\n"], ["\r", "\\r"], ["\u2028", "\\u2028"], ["\u2029", "\\u2029"]]) {
    for (const [pattern, source] of [[c, want], [`[${c}]`, `[${want}]`], [`a${c}/b`, `a${want}\\/b`], [`\u4e2d${c}`, `\u4e2d${want}`]]) {
        const re = new RegExp(pattern);
        assert(re.source, source);
        assert(String(re), `/${source}/`);
        assert(eval(String(re)).exec(`a${c}/b\u4e2d${c}`)[0], re.exec(`a${c}/b\u4e2d${c}`)[0]);
    }
}
// after a backslash the terminator is the same character
assert(new RegExp("a\\\n").source, "a\\n");
assert(new RegExp("\\\u2028").source, "\\u2028");
assert(eval(String(new RegExp("a\\\nb"))).test("a\nb"), true);
// [] and [^] are whole classes, and a slash after them is outside
assert(new RegExp("[]/").source, "[]\\/");
assert(new RegExp("[^]/").source, "[^]\\/");
assert(new RegExp("[/]/").source, "[/]\\/");
assert(new RegExp("[[/]").source, "[[/]");
assert(eval(String(new RegExp("[^]/"))).test("x/"), true);
