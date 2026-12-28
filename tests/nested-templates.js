import { assert } from "./assert.js";

// A template in a template takes the inner one as it is, and does not copy its text at every level.
const nest = (n) => n === 0 ? "leaf" : `<div>${nest(n - 1)}</div>`;

assert(nest(3), "<div><div><div>leaf</div></div></div>");
assert(nest(500).length, 11 * 500 + 4);
// what is not a string is converted, in order, and once
const log = [];
const o = (name) => ({ toString() { log.push(name); return name; }, valueOf() { log.push("no"); } });
assert(`${o("a")}-${o("b")}${1}${null}${1.5}${2n}`, "a-b1null1.52");
assert(log.join(), "a,b");
// a string of several pieces is a key as well
let key = "";
for (let i = 0; i < 2000; i++)
    key += "ab" + i;
const holder = { [key]: 1 };
assert(holder[`${key}`], 1);
holder[`${key}`]++;
assert(Object.keys(holder).join() === key);
assert(holder[key], 2);

// a string that grows at both ends, in one-byte and in two-byte pieces of all lengths, is the same text as one that is joined
{
    const parts = ["", "a", "\u0101", "bc".repeat(100), "\u0202".repeat(300), "d".repeat(512), "e".repeat(513), "\u0303f".repeat(400), "-", "\xe9"];
    let s = "x".repeat(9000), seed = 7;
    const front = [], back = [];

    for (let i = 0; i < 3000; i++) {
        seed = (seed * 1103515245 + 12345) & 0x7fffffff;
        const a = parts[(seed >> 8) % 10], b = parts[(seed >> 16) % 10];

        front.push(a);
        back.push(b);
        s = `${a}${s}${b}`;
    }
    const whole = front.reverse().join("") + "x".repeat(9000) + back.join("");

    assert(s.length, whole.length);
    assert(s === whole);
}

function time(depth, times) {
    let best = Infinity;

    for (let k = 0; k < 5; k++) {
        const t = performance.now();

        for (let i = 0; i < times; i++) {
            let s = "leaf";

            for (let n = 0; n < depth; n++)
                s = `<div>${s}</div>`;
        }
        best = Math.min(best, performance.now() - t);
    }
    return best;
}
time(200, 200);
// on a busy machine one of the two can be interrupted, but not each time
let few, deep, tries = 0;
do {
    few = time(200, 200);
    deep = time(3200, 200);
} while (deep >= few * 16 * 5 + 20 && ++tries < 10);
assert(tries < 10, true, `200 levels: ${few} ms, 3200: ${deep} ms`);
