// A function that is first called later knows from the first reading where the functions in it end and what they take from around them.
import { assert } from "./assert.js";

const pad = "/* " + "-".repeat(170) + " */\n";
const source = `(function () {
    let top = 1; const log = [];
    function module(name, x) {
        "use strict";
        var local = name + x;
        const arrow = (a, b) => { ${pad} top++; return [a, b, local, this === undefined, typeof arguments[1]].join(); };
        function* gen(n) { ${pad} for (let i = 0; i < n; i++) { const inner = () => { ${pad} return i + local; }; yield inner(); } }
        const object = { get size() { ${pad} return local.length; }, m(k) { ${pad} return super.toString === Object.prototype.toString && k; },
            async later() { ${pad} await null; log.push(local); }, "a b"() { ${pad} return \`t\${local}{}\`; } };
        const self = function rec(n) { ${pad} return n ? rec(n - 1) + 1 : local; };
        function outer(a) { ${pad} var b = 2; function middle(c) { ${pad} let d = 3; return function deepest(e) { ${pad} return [a, b, c, d, e, local, top].join("-"); }; } return middle; }
        function odd(a, { c } = { c: 4 }, ...rest) { ${pad} return (() => { ${pad} return a + c + rest.length + /[}{]/.source.length; })(); }
        function lines() {
            ${pad}
            return new Error("here").stack; }
        return { arrow, gen, object, self, outer, odd, lines, newer: function () { ${pad} return new.target !== undefined; }, own: function () { ${pad} return top; } };
    }
    return { module, log };
})()`;
const { module, log } = (0, eval)(source);
for (let i = 0; i < 40; i++) {
    const m = module("n", i), l = "n" + i;
    assert(m.arrow(1, 2), `1,2,${l},true,number`);
    assert([...m.gen(2)].join(), `0${l},1${l}`);
    assert([m.object.size, m.object.m(7), m.object["a b"]()].join(), `${l.length},7,t${l}{}`);
    assert(m.self(2), l + "11");
    assert(m.outer(1)(5)(6), `1-2-5-3-6-${l}-${m.own()}`);
    assert(m.odd(1), 9);
    assert(new m.newer() instanceof m.newer);
    m.object.later();
    if (i === 0) assert(m.lines().includes(":" + (source.slice(0, source.indexOf('new Error("here")')).split("\n").length) + ":"));
    assert(m.outer.toString().endsWith("return middle; }"));
}
await null; await null;
assert(log.length, 40);
