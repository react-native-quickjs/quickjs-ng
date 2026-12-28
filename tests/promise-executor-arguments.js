/* An executor that takes only `resolve` gets no reject function, unless something can tell. */
function assert(ok, what) { if (!ok) throw Error("failed: " + what); }
const seen = [];
const count = (what, n, f) => { for (let i = 0; i < 40; i++) f(seen); assert(seen.length === 40 && seen.every(x => x === n), what + ": " + seen[0]); seen.length = 0; };
count("arguments", 2, s => new Promise(function (r) { s.push(arguments.length); }));
count("arguments kept", 2, s => new Promise(function () { const a = arguments; s.push((() => a.length)()); }));
count("arguments in an arrow function inside", 2, s => new Promise(function (r) { (() => s.push(arguments.length))(); }));
count("the second of arguments", "function", s => new Promise(function (r) { s.push(typeof arguments[1]); }));
count("strict", 2, s => new Promise(function (r) { "use strict"; s.push(arguments.length); }));
count("rest", 2, s => new Promise((...a) => { s.push(a.length); }));
count("rest behind one", 1, s => new Promise((r, ...a) => { s.push(a.length); }));
count("eval", 2, s => new Promise(function (r) { s.push(eval("arguments.length")); }));
count("apply", 2, s => { const g = (...a) => s.push(a.length); new Promise(function (r) { g.apply(null, arguments); }); });
count("a method", 2, s => new Promise({ m(r) { s.push(arguments.length); } }.m));
count("a bound function", 2, s => new Promise((function () { s.push(arguments.length); }).bind(null)));
count("a proxy", 2, s => new Promise(new Proxy(r => {}, { apply(t, that, a) { s.push(a.length); } })));
count("a generator", 2, s => new Promise(function* (r) { s.push(arguments.length); }) && s.push(2));
count("two parameters", "function", s => new Promise((a, b) => { s.push(typeof b); }));

let kept, unhandled = 0;
class P extends Promise {}
const settle = (async () => {
    for (let i = 0; i < 300; i++) {
        assert(await new Promise(r => r(i)) === i, "resolved");
        assert(await new P(r => r(Promise.resolve(i))) === i, "a promise as the value");
        let e = null;
        try { await new Promise(r => { throw i; }); } catch (x) { e = x; }
        assert(e === i, "thrown");
        assert(await new Promise(r => { r(i); throw 1; }) === i, "thrown behind the call of resolve");
        e = null;
        try { await new Promise(r => { kept = r; throw i; }); } catch (x) { e = x; }
        kept(5);
        assert(e === i, "thrown, then resolved");
        kept(6);
        assert(kept.length === 1 && kept.name === "" && !kept.hasOwnProperty("prototype"), "the function's properties");
        kept.more = [kept, i];                      /* a ring through the function */
        kept.x = kept.y = kept.z = 1;
        const p = new Promise((r, j) => { kept = j; r.j = j; j.r = r; });    /* both, in a ring, never settled */
        p.kept = kept;
        kept = null;
    }
    assert(await Promise.race([new Promise(r => {}), 3]) === 3, "never settled");
})();
settle.then(() => {}, e => { print(e.message, e.stack); throw e; });
