/* The array of a match and an object with more than eight fields are made in cells of their own sizes: objects made next to each other
   after matches of every size keep all their fields. */
import { assert } from "./assert.js";

const groups = [/(a)/, /(a)(b)?(c)?/, /(a)(b)?(c)?(d)?(e)?/, /(a)(b)?(c)?(d)?(e)?(f)?(g)?/];
const matches = (s) => groups.map((r) => r.exec(s));
const check = (ms, index) => ms.forEach((m, k) => {
    assert(m.index, index);
    assert(m.length, 2 * k + 2);
    assert(m.join(), ["a,a", "abc,a,b,c", "abcde,a,b,c,d,e", "abcdefg,a,b,c,d,e,f,g"][k]);
});
const names = (n) => Array.from({ length: n }, (_, i) => "f" + i);
const literal = (n) => new Function("v", "return {" + names(n).map((x, i) => x + ": v + " + i) + "}");
const constructed = (n) => {
    const C = new Function("v", names(n).map((x, i) => "this." + x + " = v + " + i).join(";"));
    return (v) => new C(v);
};

check(matches("xabcdefg"), 1);
for (const kind of [literal, constructed]) {
    for (let n = 5; n < 40; n++) {
        const make = kind(n);
        for (let round = 0; round < 10; round++) {
            const before = matches("xabcdefg"), a = make(round), b = make(100), c = make(200), after = matches("abcdefg");
            for (const [o, base] of [[a, round], [b, 100], [c, 200]])
                for (let i = 0; i < n; i++)
                    assert(o["f" + i], base + i);
            check(before, 1);
            check(after, 0);
        }
    }
}
