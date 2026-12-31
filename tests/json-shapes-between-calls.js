/* What JSON.parse remembers of the shapes of objects from one text to the next does not show: texts with repeated keys, with some of the keys of
   the texts before and with nested objects give the keys and values that are written in them. */
import { assert } from "./assert.js";

let seed = 12345;
function rnd(n) {
    seed = (Math.imul(seed, 1103515245) + 12345) & 0x7fffffff;
    return (seed >> 8) % n;
}
const names = ["a", "b", "c", "d", "e", "long name", "\u00e9"];

/* a text and what it means, kept as a list of [key, meaning] in the order of the first time of each key */
function make(depth) {
    const n = rnd(6), text = [], entries = [];
    for (let i = 0; i < n; i++) {
        const key = names[rnd(names.length)];
        let value, t;
        if (depth > 0 && rnd(4) === 0) {
            value = make(depth - 1);
            t = value.text;
        } else {
            value = rnd(3) === 0 ? "s" + rnd(9) : rnd(1000);
            t = JSON.stringify(value);
        }
        text.push(JSON.stringify(key) + ":" + t);
        const old = entries.find((e) => e[0] === key);
        if (old)
            old[1] = value;
        else
            entries.push([key, value]);
    }
    return { text: "{" + text.join(",") + "}", entries };
}

function check(o, want, text) {
    assert(Reflect.ownKeys(o).join("|"), want.entries.map((e) => e[0]).join("|"), text);
    for (const [key, value] of want.entries) {
        if (typeof value === "object")
            check(o[key], value, text);
        else
            assert(o[key], value, text);
    }
}

/* the object leaves the remembered keys, and later has as many as those */
for (const text of ['{"a":1,"b":[1,2,{"c":null}],"d":"x"}', '{}', '{"a":[]}', '{"b":1,"a":2,"1":3,"0":4}'])
    JSON.parse(text);
assert(Object.keys(JSON.parse('{"a":1,"a":2,"b":3,"a":4}')).join(), "a,b");
assert(JSON.stringify(JSON.parse('{"a":1,"a":2,"b":3,"a":4}')), '{"a":4,"b":3}');

for (let i = 0; i < 20000; i++) {
    const w = make(2);
    check(JSON.parse(w.text), w, w.text);
    if (i % 7 === 0) {
        const list = [make(1), make(1), w];
        const got = JSON.parse("[" + list.map((x) => x.text).join(",") + "]");
        list.forEach((x, k) => check(got[k], x, x.text));
    }
}
