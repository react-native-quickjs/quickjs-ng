// split and one-character strings: the strings of split(""), substring, slice and charAt are the same characters, and good names.
import { assert } from "./assert.js";

const all = Array.from({ length: 300 }, (_, i) => String.fromCharCode(i)).join("");
for (let round = 0; round < 3; round++) {
    const parts = all.split("");
    assert(parts.length, 300);
    for (let i = 0; i < 300; i++) {
        assert(parts[i].length, 1);
        assert(parts[i].charCodeAt(0), i);
        assert(all.substring(i, i + 1), parts[i]);
        assert(all.slice(i, i + 1), parts[i]);
        assert(all.charAt(i), parts[i]);
        assert(all[i], parts[i]);
    }
    assert(parts.join(""), all);
    const o = {};
    for (const c of parts) o[c] = (o[c] || 0) + c.charCodeAt(0);
    for (const c of parts) { assert(o[c], c.charCodeAt(0)); assert(c in o); }
    assert(Object.keys(o).length, 300);
    assert(Object.keys(o).slice(0, 10).join(""), "0123456789");
    const names = { a: 1, b: 2, "0": 3, " ": 4, "\u00e9": 5, "\u0100": 6, $: 7, toString: 8 };
    assert("ab0 \u00e9\u0100$".split("").map((c) => names[c]).join(), "1,2,3,4,5,6,7");
    assert("\ud83d\ude00x".split("").map((c) => c.charCodeAt(0).toString(16)).join(), "d83d,de00,78");
    assert("abc".split("", 2).join(), "a,b"); assert("abc".split("", 0).length, 0); assert("abc".split("", -1).length, 3); assert("abc".split("", 9).length, 3);
    assert("".split("").length, 0); assert("".split(",").length, 1); assert("".split(undefined)[0], "");
    assert("a,b,,c".split(",").join("|"), "a|b||c"); assert(",".split(",").length, 2); assert("a,b,c".split(",", 2).join("|"), "a|b"); assert("a,b".split(",", 2).length, 2);
    assert("abab".split("ab").length, 3); assert("aaa".split("aa").join("|"), "|a"); assert("ab".split("abc")[0], "ab"); assert("abc".split("c").join("|"), "ab|");
    assert("abc".split().join("|"), "abc"); assert("abc".split(undefined, 0).length, 0); assert("\u0100-\u0101".split("-")[1], "\u0101");
    const own = "xyz".split(""); own.push("w"); own[1] = 5; own.length = 6; assert(own.join(), "x,5,z,w,,"); assert(Array.isArray(own));
}
/* the pieces are elements of a new array, whatever the prototype has */
Object.defineProperty(Array.prototype, 1, { set() { throw new Error("set"); }, get() { return "inherited"; }, configurable: true });
assert("a,b,c".split(",")[1], "b"); assert("abc".split("")[1], "b"); assert("a".split("")[1], "inherited");
delete Array.prototype[1];
