import { assert } from "./assert.js";

// Slices of a large text that are made and dropped in a loop, as a parser does with the rest of its input before a regexp test.
const text = "let a = 1; ".repeat(20000);
const word = /^[a-z]+/;
let words = 0;
for (let pos = 0; pos < 60000; pos += 11) {
    if (word.test(text.slice(pos)))
        words++;
}
assert(words, 5455);

// The slice alone keeps its parent: the characters stay readable, and the memory of the dropped ones comes back.
let kept = [], sum = 0;
for (let i = 0; i < 3000; i++) {
    let s = ("x" + i + "y").padEnd(300000, "z").slice(1);
    sum += s.charCodeAt(0) + s.length;
    if (i % 1000 === 0)
        kept.push(s);
}
assert(sum, 900148995);
assert(kept.map((s) => s.slice(0, 5) + s.length).join(), "0yzzz299999,1000y299999,2000y299999");

// A slice of a slice, and a slice joined to a string.
let deep = text;
for (let i = 0; i < 1000; i++)
    deep = deep.slice(11);
assert(deep.length, text.length - 11000);
assert((deep.slice(1) + "!").endsWith("a = 1; !"), true);
