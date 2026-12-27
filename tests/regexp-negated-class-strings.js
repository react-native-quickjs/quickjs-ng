import { assert } from "./assert.js";

const accepts = (source) => { try { new RegExp(source, "v"); return true; } catch (e) { assert(e instanceof SyntaxError); return false; } };
for (const [source, expected] of [
    ["[^\\q{foo}&&\\q{bar}]", false], ["[^\\q{foo}&&a]", true], ["[^a&&\\q{foo}]", true], ["[^\\q{foo}--\\q{foo}]", false],
    ["[^a--\\q{foo}]", true], ["[^\\q{foo}]", false], ["[^\\q{a|b}]", true], ["[^\\q{}]", false], ["[^[\\q{foo}&&\\q{bar}]a]", false],
    ["[^[\\q{foo}&&a]b]", true], ["[^\\q{foo}&&\\q{foo}&&a]", true], ["[\\q{foo}&&\\q{bar}]", true],
])
    assert(accepts(source), expected, source);
