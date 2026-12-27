import { assert, assertThrows } from "./assert.js";

const AsyncFunction = (async () => {}).constructor;
const GeneratorFunction = (function* () {}).constructor;
globalThis.touched = false;
for (const Constructor of [Function, AsyncFunction, GeneratorFunction]) {
    for (const parts of [
        ["/*", "*/){"], ["a=`", "`,b=1){"], ["}), touched = true, (function() {"], ["){}), touched = true, (function(", ""], ["a=function(", "}) {"],
        [") { return 1; }, function (", ""], ["}, function () {"], ["a = '\\", "') {"], ["é) {}), (function (", ""],
    ])
        assertThrows(SyntaxError, () => new Constructor(...parts));
}
assert(touched, false);

// a text that eval has run is checked for all that
const text = "}), touched = 1, (function() {";
const whole = "(function anonymous(\n) {\n" + text + "\n})";
for (let i = 0; i < 4; i++)
    (0, eval)(whole);
assertThrows(SyntaxError, () => new Function(text));

assert(new Function("a", "b", "return a + b")(1, 2), 3);
assert(new Function("a /* ) { */", "b = `) {`, // ) {", "return a + b")(1), "1) {");
assert(new Function("a = 'é€\ud83d\ude00\ud800'", "/* { */ return a.length // }")(), 5);
assert(new Function("a = (() => { return ')' })()", "return a")(), ")");
assert(new Function()(), undefined);
assert(new Function("//", "return 1")(), 1);
assert(new Function("a,b", "return a * b").toString(), "function anonymous(a,b\n) {\nreturn a * b\n}");
