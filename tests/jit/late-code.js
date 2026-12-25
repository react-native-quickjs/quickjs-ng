/* Code loaded after the compiled code was made changes what that code relies on, once in every way there is. */
const G = globalThis, ways = {
    store: "P.m = function () { return 100; };",
    storeKey: "var k = 'm'; P[k] = function () { return 101; };",
    storeLoop: "for (var i = 0; i < 50; i++) P.m = i < 49 ? P.m : function () { return 102; };",
    storeOther: "function w(o, f) { o.m = f; } for (var i = 0; i < 300; i++) w({ m: 1 }, i); w(P, function () { return 103; });",
    define: "Object.defineProperty(P, 'm', { value: function () { return 104; }, configurable: true, writable: true });",
    getter: "Object.defineProperty(P, 'm', { get: function () { return function () { return 105; }; }, configurable: true });",
    remove: "delete P.m; Object.getPrototypeOf(P).m = function () { return 106; };",
    assign: "Object.assign(P, { m: function () { return 107; } });",
    reflect: "Reflect.set(P, 'm', function () { return 108; });",
    proto: "Object.setPrototypeOf(o, { m: function () { return 109; }, n: P.n });",
    own: "o.m = function () { return 110; };",
    withs: "with (P) { m = function () { return 111; }; }",
    destructure: "({ a: P.m } = { a: function () { return 112; } }); [P.zz] = [1];",
    freezeStore: "P.m = function () { return 113; }; Object.freeze(P);",
};
const out = [];
for (const name in ways) for (const late of [0, 1]) {
    const Base = { hasOwn2() { return 0; } };
    G.P = Object.create(Base); G.P.m = function () { return this.f; }; G.P.n = function () { return 2; };
    G.o = Object.create(G.P); G.o.f = 1;
    const call = new Function("o", "return o.m() + o.n();"), loop = new Function("o", "c", "var s = 0; for (var i = 0; i < 3000; i++) s += c(o); return s;");
    const a = loop(o, call) + loop(o, call);
    const src = late ? "(function () { " + ways[name] + " })()" : ways[name];
    (0, eval)(src);
    out.push(name + late + ":" + a + ":" + loop(o, call));
}
print(out.join("\n"));
{   /* a method of a builtin prototype, and a class with a private brand made by later code */
    const f = new Function("a", "a.push(1); return a.length;");
    let s = 0;
    for (let i = 0; i < 5000; i++) s += f([]);
    (0, eval)("var oldPush = Array.prototype.push; Array.prototype.push = function (x) { this[0] = x; this[1] = x; return 2; };");
    for (let i = 0; i < 100; i++) s += f([]);
    (0, eval)("Array.prototype.push = oldPush;");
    for (let i = 0; i < 5000; i++) s += f([]);
    print(s);
}
