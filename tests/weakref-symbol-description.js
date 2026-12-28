/* A symbol goes when nothing names it, also when the string or number that describes it is still used. */
import * as std from "qjs:std";
import { assert } from "./assert.js";

const alive = (refs) => refs.filter((r) => r.deref() !== undefined).length;
const step = () => new Promise((ok) => ok()).then(() => {});
const strings = Array.from({ length: 100 }, (_, i) => "text " + i);
const make = {
    "a number": (i) => Symbol(i),
    "a large number": (i) => Symbol(i + 100000),
    "a fraction": (i) => Symbol(i + 0.5),
    "a string that is used": (i) => Symbol(strings[i]),
    "a new string": (i) => Symbol("new " + i),
    "a constant": () => Symbol("constant"),
    "nothing": () => Symbol(),
};
const refs = {}, held = [];

(function () {
    for (const name in make) {
        refs[name] = [];
        for (let i = 0; i < 100; i++)
            refs[name].push(new WeakRef(make[name](i)));
    }
    for (let i = 0; i < 100; i++)
        held.push(Symbol(strings[i]));
})();
await step();
std.gc();
for (const name in make)
    assert(alive(refs[name]), 0, name);
// the strings are as they were, and so are the symbols that are used
for (let i = 0; i < 100; i++) {
    assert(strings[i], "text " + i);
    assert(held[i].description, strings[i]);
    assert(held[i].toString(), `Symbol(text ${i})`);
    assert({ [strings[i]]: i }["text " + i], i);
    assert({ [held[i]]: i }[strings[i]], undefined);
}
