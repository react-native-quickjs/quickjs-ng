out = (function () {
    class A { #p = 1; static s = [1]; x = { y: 2 }; get p() { return this.#p; } set p(v) { this.#p = v; } static #q() { return 5; } static q() { return A.#q(); } m(...r) { return r.length; } }
    class B extends A { constructor(a) { super(); this.a = a; } m(...r) { return super.m(...r, 1) + this.p; } [Symbol.toPrimitive]() { return "B" + this.a; } }
    const l = []; for (let i = 0; i < 12; i++) l.push(new B(i));
    l[3].p = 7;
    class E extends Array { sum() { return this.reduce((a, b) => a + b, 0); } }
    class X extends Error { constructor(m) { super(m); this.name = "X"; } }
    let e; try { throw new X("why"); } catch (x) { e = x; }
    const f = function () { return this.v; }.bind({ v: 4 });
    return l.map((b) => b.m(1, 2)).join() + `${l[2]}` + E.of(1, 2, 3).sum() + A.q() + e + (typeof e.stack) + f() + Reflect.construct(B, [6]).a;
})();
