out = (function () {
    const r = [];
    function f(n) { try { if (n === 0) throw new TypeError("deep"); f(n - 1); } finally { r.push(n); } }
    try { f(8); } catch (e) { r.push(e.message, typeof e.stack); }
    for (const t of [() => null.x, () => undefined.f(), () => { "use strict"; zz = 1; }, () => (void 0)(), () => new (class { constructor() { this.a.b; } }), () => BigInt(1.5), () => [].reduce(), () => { const c = 1; c = 2; }, () => "x".repeat(-1), () => new Array(-1), () => decodeURI("%"), () => JSON.parse("{"), () => new RegExp("("), () => eval("a b")])
        try { t(); r.push("none"); } catch (e) { r.push(e.constructor.name); }
    out: { try { break out; } finally { r.push("b"); } }
    const e = new AggregateError([new Error("a", { cause: 1 })], "m"); r.push(e.errors[0].cause);

    return r.join();
})();
