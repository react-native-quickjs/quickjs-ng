// `super` in the methods of classes and objects that are inside functions which wait for their first call, at several depths and in every kind of member.
function assert(a, b, m) { if (a !== b) throw Error((m || "") + ": got |" + a + "|, expected |" + b + "|"); }
class V {
    constructor(k) { this.k = k; }
    a(n) { return "a" + n; }
    get g() { return "g" + this.k; }
    set g(v) { this.set = "set" + v; }
    static s(n) { return "s" + n; }
    async p(n) { return "p" + n; }
}
class S extends V {
    a(n) { return "S" + super.a(n); }
    static s(n) { return "S" + super.s(n); }
}
function plain(n) {
    class C extends S {
        a(q) { let r = super.a(q); if (n && n.func) { let o = f(n.a, n.b, n.c); if (!o.func) throw new Error("Could" + n.func + (o.x.length ? "; tried" + o.x.join("n") : "")); n.go(o); } return r; }
    }
    return new C(1).a(n);
}
function members(n) {
    class C extends S {
        a(q) { if (n && n.func) { let o = f(n.a, n.b, n.c); if (!o.func) throw new Error("Could" + n.func + (o.x.length ? "; tried" + o.x.join("n") : "")); n.go(o); } return "C" + super["a"](q); }
        arrow(q) { let f = () => { if (n && n.func) { let o = f(n.a, n.b, n.c); if (!o.func) throw new Error("Could" + n.func + (o.x.length ? "; tried" + o.x.join("n") : "")); n.go(o); } return () => super.a(q); }; return f()(); }
        get g() { if (n && n.func) { let o = f(n.a, n.b, n.c); if (!o.func) throw new Error("Could" + n.func + (o.x.length ? "; tried" + o.x.join("n") : "")); n.go(o); } return "C" + super.g; }
        set g(v) { if (n && n.func) { let o = f(n.a, n.b, n.c); if (!o.func) throw new Error("Could" + n.func + (o.x.length ? "; tried" + o.x.join("n") : "")); n.go(o); } super.g = v + 1; }
        static s(q) { if (n && n.func) { let o = f(n.a, n.b, n.c); if (!o.func) throw new Error("Could" + n.func + (o.x.length ? "; tried" + o.x.join("n") : "")); n.go(o); } return "C" + super.s(q); }
        *gen(q) { if (n && n.func) { let o = f(n.a, n.b, n.c); if (!o.func) throw new Error("Could" + n.func + (o.x.length ? "; tried" + o.x.join("n") : "")); n.go(o); } yield super.a(q); yield super.g; }
        field = super.a("f") + (() => super.a("h"))();
        static st = super.s("t");
        #priv(q) { if (n && n.func) { let o = f(n.a, n.b, n.c); if (!o.func) throw new Error("Could" + n.func + (o.x.length ? "; tried" + o.x.join("n") : "")); n.go(o); } return super.a(q); }
        viaPriv(q) { if (n && n.func) { let o = f(n.a, n.b, n.c); if (!o.func) throw new Error("Could" + n.func + (o.x.length ? "; tried" + o.x.join("n") : "")); n.go(o); } return this.#priv(q); }
        dflt(q = super.a("d")) { if (n && n.func) { let o = f(n.a, n.b, n.c); if (!o.func) throw new Error("Could" + n.func + (o.x.length ? "; tried" + o.x.join("n") : "")); n.go(o); } return q; }
    }
    let c = new C(n), out = [c.a(1), c.arrow(2), c.g, C.s(3), [...c.gen(4)].join(), c.field, C.st, c.viaPriv(5), c.dflt()];
    c.g = 6;
    out.push(c.set);
    return out.join("|");
}
function objects(n) {
    let base = { m(q) { return "base" + q; } };
    let o = { __proto__: base, m(q) { if (n && n.func) { let o = f(n.a, n.b, n.c); if (!o.func) throw new Error("Could" + n.func + (o.x.length ? "; tried" + o.x.join("n") : "")); n.go(o); } return "o" + super.m(q); }, k: { __proto__: base, m(q) { if (n && n.func) { let o = f(n.a, n.b, n.c); if (!o.func) throw new Error("Could" + n.func + (o.x.length ? "; tried" + o.x.join("n") : "")); n.go(o); } let f = () => super.m(q); return "k" + f(); } } };
    return o.m(n) + o.k.m(n);
}
function deep(n) {
    if (n && n.func) { let o = f(n.a, n.b, n.c); if (!o.func) throw new Error("Could" + n.func + (o.x.length ? "; tried" + o.x.join("n") : "")); n.go(o); }
    function inner(k) {
        if (n && n.func) { let o = f(n.a, n.b, n.c); if (!o.func) throw new Error("Could" + n.func + (o.x.length ? "; tried" + o.x.join("n") : "")); n.go(o); }
        class D extends S {
            a(q) {
                if (n && n.func) { let o = f(n.a, n.b, n.c); if (!o.func) throw new Error("Could" + n.func + (o.x.length ? "; tried" + o.x.join("n") : "")); n.go(o); }
                class E extends D2 { a(w) { if (n && n.func) { let o = f(n.a, n.b, n.c); if (!o.func) throw new Error("Could" + n.func + (o.x.length ? "; tried" + o.x.join("n") : "")); n.go(o); } return "E" + super.a(w); } }
                return super.a(q) + new E(0).a(k);
            }
        }
        class D2 extends S { a(w) { if (n && n.func) { let o = f(n.a, n.b, n.c); if (!o.func) throw new Error("Could" + n.func + (o.x.length ? "; tried" + o.x.join("n") : "")); n.go(o); } return "D2" + super.a(w); } none(w) { if (n && n.func) { let o = f(n.a, n.b, n.c); if (!o.func) throw new Error("Could" + n.func + (o.x.length ? "; tried" + o.x.join("n") : "")); n.go(o); } return w; } }
        return new D(0).a(n) + new D2(0).none(k);
    }
    return inner(n + 1);
}
for (var i = 0; i < 3; i++) {
    assert(plain(i), "Sa" + i);
    assert(members(i), "CSa1|Sa2|Cg" + i + "|CSs3|Sa4,g" + i + "|SafSah|Sst|Sa5|Sad|set7", "members");
    assert(objects(i), "obase" + i + "kbase" + i, "objects");
    assert(deep(i), "Sa" + i + "ED2Sa" + (i + 1) + (i + 1), "deep");
}
