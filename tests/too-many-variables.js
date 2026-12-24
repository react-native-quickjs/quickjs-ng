// A function has room for 65535 variables. One more is a SyntaxError that says so, whatever the parser was at when it found out.
import { assert } from "./assert.js";

const LIMIT = 65535;

function names(prefix, count) {
    const a = [];
    for (let i = 0; i < count; i++)
        a.push(prefix + i);
    return a.join(",");
}

function message(source) {
    try {
        (0, eval)(source);
    } catch (e) {
        return `${e.name}: ${e.message}`;
    }
    return "no error";
}

const expected = `SyntaxError: too many variables declared (only ${LIMIT - 1} allowed)`;
const rest = {
    "nothing": "",
    "a class": "class A { constructor() { this.a = 1; } #p() {} m() { return this.#p(); } }",
    "a class with fields": "class A { static a = 1; b = 2; ['c'] = 3; }",
    "a switch": "switch (v0) { case 1: v1 = 2; break; default: v1 = 3; case 4: v1 = 5; }",
    "a loop": "for (const x of [1]) { for (let i = 0; i < 2; i++) v2 = () => i + x; }",
    "a pattern": "var { a, b: [c, d = 1], ...e } = { b: [] };",
    "a handler": "try { v0(); } catch ({ message }) { v1 = message; } finally { v2 = 1; }",
    "this in an arrow function": "v0 = () => this;",
};
const wrong = [];
function check(what, source, fits) {
    const got = message(source);
    if (got !== (fits ? "no error" : expected))
        wrong.push(`${what}: ${got}`);
}

for (const [what, text] of Object.entries(rest))
    check(what, `(function () { var ${names("v", LIMIT + 1)}; ${text} })`, false);
check("as many as fit", `(function () { var ${names("v", LIMIT)}; })`, true);

// variables that the parser adds: the result of a program, what a finally block keeps of it, and `this`
const finish = "try { 1; } finally { 2; } ";
const later = {
    "a switch": "switch (3) { case 1: 4; break; default: 5; case 6: 7; }",
    "a class": "(class { constructor() { this.a = 1; } #p() {} m() { return this.#p(); } });",
    "nothing": "",
};
for (const [what, text] of Object.entries(later)) {
    check(`finally, then ${what}`, `"use strict"; var ${names("v", LIMIT - 1)}; ${finish}${text}`, false);
    check(`finally and ${what} fit`, `"use strict"; var ${names("v", LIMIT - 10)}; ${finish}${text}`, true);
}
check("this", `(function () { var ${names("v", LIMIT)}; return this; })()`, false);
check("this for a direct eval", `(function () { var ${names("v", LIMIT)}; eval(""); })()`, false);
assert(wrong.join("\n"), "");

// a function with a direct eval holds every variable around it
assert(message(`(function () { var ${names("v", 33000)}; return function () { var ${names("w", 33000)}; return function () { return eval("1"); }; }; })()()()`),
       `SyntaxError: too many closure variables used (only ${LIMIT - 1} allowed)`);
