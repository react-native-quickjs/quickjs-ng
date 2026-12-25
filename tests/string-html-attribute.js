/* The attribute of the HTML methods of strings is converted as any value: undefined and null have a text. */
import { assert } from "./assert.js";

assert("x".anchor(), '<a name="undefined">x</a>');
assert("x".link(null), '<a href="null">x</a>');
assert("x".fontcolor(undefined), '<font color="undefined">x</font>');
assert("x".fontsize('"1"'), '<font size="&quot;1&quot;">x</font>');
