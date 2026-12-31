out = (function () {
    const fs = []; for (let i = 0; i < 30; i++) { let c = i; fs.push({ up: () => ++c, get: () => c + i }); }
    for (const f of fs) f.up();
    function rec(n) { return n === 0 ? (() => n) : (() => rec(n - 1)() + n); }
    function args(a, b = () => a, { c, ...d } = { c: 1, e: 2 }) { a = 5; arguments[0] = 6; return b() + c + d.e + arguments.length; }
    const counter = (() => { let n = 0; return { inc() { n++; return this; }, get n() { return n; } }; })();
    return fs.map((f) => f.get()).join() + rec(15)() + args(1) + counter.inc().inc().n + eval("(() => fs.length)()") + new Function("a", "return a * 2")(4);
})();
