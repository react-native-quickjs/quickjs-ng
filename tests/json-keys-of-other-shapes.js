/* The shape cache of JSON.parse: objects that leave the cached shape at every place, and keys that repeat. */
import { assert } from "./assert.js";

const rows = [];
for (let i = 0; i < 60; i++) {
    const o = {};
    for (let k = 0; k < 6; k++)
        o[k === i % 7 ? `own${i}` : `k${k}`] = { [`n${i % 3}`]: k, z: [i, { [`d${k & 1}`]: 1 }] };
    rows.push(o);
}
const text = JSON.stringify(rows);
for (let i = 0; i < 5; i++) {
    assert(JSON.stringify(JSON.parse(text)), text);
    assert(JSON.stringify(JSON.parse(text, (k, v) => v)), text);
}
