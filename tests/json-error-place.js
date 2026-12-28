// The place of a mistake in JSON is counted in units of the string, and an empty line is a line.
import { assert } from "./assert.js";

function place(text) {
    try {
        JSON.parse(text);
    } catch (e) {
        return e.message.slice(e.message.indexOf("at position"));
    }
    return "none";
}

assert(place('{"a" 1}'), "at position 5 (line 1 column 6)");
assert(place('{\n"a":1,\n\n b}'), "at position 11 (line 4 column 2)");
assert(place('{\r\n"a" 1}'), "at position 7 (line 2 column 5)");
assert(place('{"é" 1}'), "at position 5 (line 1 column 6)");
assert(place('{"\u4e2d\u{1f600}" 1}'), "at position 7 (line 1 column 8)");
