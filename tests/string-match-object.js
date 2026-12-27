import { assert } from "./assert.js";

for (const [method, symbol] of [["match", Symbol.match], ["matchAll", Symbol.matchAll], ["search", Symbol.search]]) {
    const log = [];
    const pattern = new Proxy({}, {
        get(target, key) {
            log.push(key);
            return key === "toString" ? () => "b" : undefined;
        },
    });
    const result = "abc"[method](pattern);
    assert(method === "search" ? result : [...result][0][0], method === "search" ? 1 : "b");
    assert(log[0], symbol);
    assert(log.filter((key) => key === Symbol.match).length, method === "match" ? 1 : method === "matchAll" ? 1 : 0);
}

// a regular expression that says it is none is its text
const regexp = /b/;
regexp[Symbol.match] = undefined;
assert("a/b/".match(regexp)[0], "/b/");
assert("abc".match()[0], "");
assert("undefined null".match(null)[0], "null");
