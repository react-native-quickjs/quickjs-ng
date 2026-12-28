// A function declaration that uses its own name takes the running function for it, so that it does not hold the variable that holds it: a
// dropped one is freed without a collection. That is so only if nothing can assign to the variable; else the name is the variable.
import * as std from "qjs:std";
import { assert } from "./assert.js";

const refs = [];
let held = [];

// `make` returns a function that nothing else holds
function freed(name, make) {
    held.push(make());
    refs.push([name, new WeakRef(held.at(-1))]);
}

freed("call", () => { function f(n) { return n ? f(n - 1) : 0; } assert(f(3), 0); return f; });
freed("in a block", () => { { function f() { return f; } assert(f(), f); return f; } });
freed("strict block", () => { "use strict"; { function f() { return f; } assert(f(), f); return f; } });
freed("arrow inside", () => { function f() { return () => f; } assert(f()(), f); return f; });
freed("function inside", () => { function f() { function g() { return [1].map(() => f)[0]; } return g(); } assert(f(), f); return f; });
freed("parameter", () => { function f(a = f) { return a; } assert(f(), f); return f; });
freed("typeof", () => { function f() { return typeof f; } assert(f(), "function"); return f; });
freed("generator", () => {
    function* f() { yield f; yield () => f; return f; }
    const it = f();
    assert(it.next().value, f);
    assert(it.next().value(), f);
    assert(it.next().value, f);
    return f;
});
freed("not called", () => { function f() { return f; } return f; });
freed("another of the name in a block", () => { function f() { return f; } { let f = 1; f = 2; } assert(f(), f); return f; });
freed("assigned where it is another", () => {
    function f() { return f; }
    (function (f) { f = 1; })();
    (function () { var f; f = 1; [f] = [2]; })();
    assert(f(), f);
    return f;
});
freed("copy in the outer scope", (0, eval)(`() => {
    var r;
    { function f() { return f; } r = f; }
    f = 1; // the \`var\`, not what the function sees
    if (r() !== r) throw Error("the copy was assigned");
    return r;
}`));

const asyncs = [];
freed("async", () => { async function f() { await null; return () => f; } asyncs.push(f().then(g => assert(typeof g(), "function"))); return f; });
freed("async generator", () => {
    async function* f() { yield 1; await null; yield f; }
    asyncs.push((async () => { let last; for await (const x of f()) last = x; assert(typeof last, "function"); })());
    return f;
});

// the name is the variable
function outerAssign(how) {
    function f() { return f; }
    const g = f;
    switch (how) {
    case 0: f = 1; break;
    case 1: f += "x"; break;
    case 2: f++; break;
    case 3: --f; break;
    case 4: f &&= 4; break;
    case 5: [f] = [5]; break;
    case 6: ({ f } = { f: 6 }); break;
    case 7: ({ a: f } = { a: 7 }); break;
    case 8: ({ f = 8 } = {}); break;
    case 9: [...f] = [9]; break;
    case 10: for (f of [10]); break;
    case 11: for (f in { k: 1 }); break;
    case 12: for ([f] of [[12]]); break;
    case 13: (f) = 13; break;
    case 14: ({ ...f } = { a: 14 }); break;
    }
    return g();
}
assert(outerAssign(0), 1);
assert(outerAssign(1).endsWith("x"), true);
assert(outerAssign(2), NaN);
assert(outerAssign(3), NaN);
assert(outerAssign(4), 4);
assert(outerAssign(5), 5);
assert(outerAssign(6), 6);
assert(outerAssign(7), 7);
assert(outerAssign(8), 8);
assert(outerAssign(9)[0], 9);
assert(outerAssign(10), 10);
assert(outerAssign(11), "k");
assert(outerAssign(12), 12);
assert(outerAssign(13), 13);
assert(outerAssign(14).a, 14);

// one place for each way to assign, in the function itself, one beside it and one inside; none is ever called before it is asked
const ways = {
    "f = 1": 1, "f ||= 0, f &&= 2": 2, "f ??= 0, f = 3": 3, "[f] = [4]": 4, "[[f]] = [[5]]": 5, "[f = 6] = []": 6, "({ f } = { f: 7 })": 7,
    "({ f = 8 } = {})": 8, "({ a: f } = { a: 9 })": 9, "({ a: { f } } = { a: { f: 10 } })": 10, "(f) = 11": 11, "f++": NaN, "--f": NaN, "(f)--": NaN,
    "for (f of [12]);": 12, "for ([f] of [[13]]);": 13, "for (f in { k: 1 });": "k", "for (f = 14; false;);": 14, "for ({ f } of [{ f: 15 }]);": 15,
    "[...[f]] = [16]": 16, "x = f = 17": 17, "`${f = 18}`": 18, "((a = f = 19) => a)()": 19, "class C { static { f = 20; } }": 20,
    "class C { static x = f = 21; }": 21, "eval('f = 22')": 22, "with ({}) { f = 23; }": 23, "if (0) f = 0; else f = 24": 24,
    "({ get x() { return f = 25; } }).x": 25, "({ [f = 26]: 1 })": 26, "try { throw 27 } catch (e) { f = e }": 27, "f = f && 28": 28,
};
for (const [way, want] of Object.entries(ways)) {
    const pad = "/* " + "-".repeat(200) + " */"; // so that the functions inside are noted on their own
    for (const [place, text] of Object.entries({
        itself: `function f(set) { var x; if (set) { ${way} } return f; } const g = f; g(1); return g();`,
        beside: `function f() { return f; } function h() { var x; ${way} ${pad} } const g = f; h(); return g();`,
        inside: `function f(set) { if (set) (function () { var x; return (() => { ${way} ${pad} })(); })(); return f; } const g = f; g(1); return g();`,
        around: `var x; function f() { return f; } const g = f; ${way}\n return g();`,
        deeper: `function f() { ${pad} return () => () => f; } function h() { return function () { var x; ${way} ${pad} }; } const g = f; h()(); return g()()();`,
        block: `{ function f() { return f; } var x, g = f; ${way} } return g();`,
    })) {
        const outer = `(function () { ${text} })`;
        assert(Object.is((0, eval)(outer)(), want), true, `${place}: ${way}`);
        assert(Object.is((0, eval)(`(function () { ${pad} return ${outer}(); })`)(), want), true, `${place}, in another: ${way}`);
    }
}

const sloppy = text => (0, eval)(`(function () { ${text} })`)();
assert(sloppy("var f = 1; function f() { return f; } return f;"), 1);
assert(sloppy("function f() { return f; } var g = f; var f = 1; return g();"), 1);
assert(sloppy("function f() { return f; } var g = f; var f; return g() === g;"), true);
assert(sloppy("function f() { return 1; } var g = f; function f() { return f; } return g === f && g() === f;"), true);
assert(sloppy("return (function (f) { function f() { return f; } var g = f; arguments[0] = 2; return g(); })(1);"), 2);
assert(sloppy("return (function (f) { function f() { return f; } var g = f; f = 3; return g(); })(1);"), 3);
assert(sloppy("function f(f) { return f; } return f(4);"), 4);
assert(sloppy("function f() { var f = 5; return f; } return f();"), 5);
assert(sloppy("function f() { { function f() { return 6; } } return f(); } return f();"), 6);
assert(sloppy("function f() { return delete f; } return f() === false && typeof f;"), "function");
assert(sloppy("function f() { with ({ f: 7 }) { return f; } } return f();"), 7);
assert(sloppy("function f(o) { with (o) { f = 8; } return f; } var o = { f: 0 }; return f(o) === f && o.f;"), 8);
assert(sloppy("function f() { return eval('f'); } var g = f; f = 9; return g();"), 9);
assert(sloppy("function f() { return f; } var g = f; eval('f = 10'); return g();"), 10);
assert(sloppy("function f() { return f; } var g = f; eval('var f = 11'); return g();"), 11);
assert(sloppy("var r = []; for (var i = 0; i < 3; i++) { function f() { return f; } r.push(f); } return r.every(g => g() === g) && r[0] !== r[1];"), true);
assert(sloppy("switch (1) { case 0: function f() { return f; } case 1: return f() === f; }"), true);
assert(sloppy("function f() { return f; } var g = f.bind(null); return new Proxy(f, {})() === f && g() === f;"), true);
assert(sloppy("function f() { return new.target === f; } return new f() instanceof f && f.toString();"), "function f() { return new.target === f; }");

// the names of a script and of a module are seen by others
(0, eval)("function ownGlobal() { return ownGlobal; } var ownKept = ownGlobal; ownGlobal = 12;");
assert(globalThis.ownKept(), 12);
function ownModule() { return ownModule; }
const keptModule = ownModule;
ownModule = 13;
assert(keptModule(), 13);

// in strict code the assignment is one, and no error
assert((function () { "use strict"; function f() { f = 14; return f; } return f(); })(), 14);

await Promise.all(asyncs);
// a cycle that stays until a collection: if it goes there was one, and the others prove nothing
held.push({});
held.at(-1).self = held.at(-1);
const cycle = new WeakRef(held.at(-1));
held.push({});
const plain = new WeakRef(held.at(-1));
const turn = async () => { await null; await null; };
await turn();
std.gc(); // none of them is young then: a young collection would free the cycles among them too
await turn();
held = null;
await turn();
// what has no reference goes while there is something to do
for (let round = 0, made = []; round < 100 && plain.deref(); round++) {
    await turn();
    for (let i = 0; i < 50000; i++)
        made[i % 100] = { i };
    await turn();
}
assert(plain.deref(), undefined);
if (cycle.deref())
    for (const [name, ref] of refs)
        assert(ref.deref(), undefined, name);
else
    print("function-uses-own-name: a collection ran");
