/* A name is looked up by its text: names that share a beginning, a length or a place in the table of names are not taken for each other. */
import { assert } from "./assert.js";

const evil = (0, eval);
/* long enough for the table: see JS_NAME_MIN_SOURCE */
const pad = "/*" + "-".repeat(70000) + "*/\n";
const names = [];
for (let len = 1; len <= 20; len++) {
    for (const c of ["a", "Z", "_", "$", "z", "A"])
        names.push(c.repeat(len), c.repeat(len - 1) + "b", c + "0123456789012345678".slice(0, len - 1), "q" + c.repeat(len - 1) + "9");
}
for (let i = 0; i < 9000; i++)
    names.push("n" + i.toString(36), "longer_name_" + i);
const uniq = [...new Set(names)].filter((n) => !["do", "if", "in", "of", "as", "is"].includes(n));
const source = pad + "({" + uniq.map((n, i) => n + ":" + i).join(",") + "})";
for (let round = 0; round < 2; round++) {
    const o = evil(source);
    const keys = Object.keys(o);
    assert(keys.length, uniq.length);
    for (let i = 0; i < uniq.length; i++) {
        if (o[uniq[i]] !== i || keys[i] !== uniq[i])
            assert(uniq[i] + " " + o[uniq[i]], uniq[i] + " " + i);
    }
}
/* a name that ends in an escape or in a character that is not ASCII, at each length, and one at the end of the source */
for (let len = 1; len <= 18; len++) {
    const n = "x".repeat(len);
    assert(evil(pad + `var ${n} = 1, ${n}\\u0061 = 2, ${n}é = 3, ${n}\\u{62}c = 4; [${n}, ${n}a, ${n}\u00e9, ${n}bc].join()`), "1,2,3,4");
    assert(evil(pad + `var ${n} = ${len}; ${n}`), len);
}
/* keywords stay what they are */
assert(evil(pad + "(function () { var async = 1, of = 2, get = 3, let_ = 4; if (async) return typeof of + get + let_; })()"), "number34");
for (const bad of ["var class", "var if = 1", "cl\\u0061ss A {}", "(function () { 'use strict'; var let = 1; })"]) {
    let name = "";
    try { evil(pad + bad); } catch (e) { name = e.name; }
    assert(name, "SyntaxError", bad);
}

/* hexadecimal numbers: of each length, before every kind of token, and what is no number */
for (const [text, value] of [["0x0", 0], ["0xF", 15], ["0Xff", 255], ["0x7fffffff", 2147483647], ["0x80000000", 2147483648], ["0xFFFFFFFF", 4294967295],
    ["0x100000000", 4294967296], ["0x1fffffffffffff", 9007199254740991], ["0x00000000ff", 255], ["0xf_f", 255], ["0xff.toString()", "255"],
    ["0xe+1", 15], ["0xa/0x5", 2], ["[0x1,0x2][0x1]", 2], ["0x10in{16:1}", true], ["-0x0", -0], ["0xffn", 255n], ["0xabcdef12345n", 0xabcdef12345n]]) {
    if (text === "0x10in{16:1}") {
        let name = "";
        try { evil(text); } catch (e) { name = e.name; }
        assert(name, "SyntaxError");
        continue;
    }
    assert(Object.is(evil(text), value), true, text);
}
for (const bad of ["0x", "0xg", "0x1g", "0x_1", "0x1_", "0x1é", "0x1$", "0x1\\u0061", "0x123456789g"]) {
    let name = "";
    try { evil(bad); } catch (e) { name = e.name; }
    assert(name, "SyntaxError", bad);
}
