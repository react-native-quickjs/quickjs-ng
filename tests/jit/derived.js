/* Classes that extend others: super(), new.target, and what leaves such a constructor half way. */
const log = [];
class A { constructor(x, y) { this.x = x; this.y = y; } sum() { return this.x + this.y; } }
class B extends A { constructor(x, y, t) { super(x, y); this.t = t; } }
class C extends B { z = 1; constructor(...a) { super(...a); this.w = 2; } }
class D extends B { }
class E extends D { q = this.t + 1; }
class T { constructor() { this.n = new.target.name; } }
class T1 extends T { constructor() { super(); this.m = new.target === T1; } }
class T2 extends T1 { }
class R { constructor(o) { this.a = 1; if (o) return o; } }
class R1 extends R { constructor(o) { super(o); this.b = 2; } }
class Arr extends Array { constructor(n) { super(n); this.k = n; } }
class Err extends Error { constructor(m) { super(m); this.code = 7; } }
class Th extends A { constructor(i) { super(i, 1); if (i % 97 === 5) throw new Err("t" + i); this.ok = i; } }
class Twice extends A { constructor(i) { super(i, i); if (i === 1500) super(1, 1); } }
class None extends A { constructor(i) { if (i !== 1500) super(i, i); } }
class Early extends A { constructor(i) { if (i & 1) { super(i, 0); return; } super(0, i); return { sum: () => 5 }; } }
class P extends A { #p = 3; constructor(i) { super(i, i); this.#p += i; } get p() { return this.#p; } }
class Cap extends A { constructor(i) { const f = () => super(i, 2); f(); this.g = () => this.x + i; } }
class Old extends (function Old0(v) { this.v = v; }) { constructor(v) { super(v); this.u = v; } }
function grow(i) { return i < 3000 ? i : i + 0.5; }
class G extends A { constructor(i) { super(grow(i), i * 1e6 | 0); this.s = this.x + this.y; } }
function show(o) { return Object.keys(o).map(k => k + "=" + (typeof o[k] === "function" ? "f" : o[k])).join() + ":" + Object.getPrototypeOf(o).constructor.name; }
function many(name, f, n = 4000) {
    let h = 0, last;
    for (let i = 0; i < n; i++) {
        try { last = f(i); const s = show(last); for (let k = 0; k < s.length; k++) h = (h * 31 + s.charCodeAt(k)) | 0; }
        catch (e) { h = (h * 31 + e.message.length) | 0; if (i > n - 200 || i === 1500) log.push(e.constructor.name + " " + e.message); }
    }
    print(name, h, show(last), log.splice(0).join("; "));
}
many("B", i => new B(i, 1, 2)); many("C", i => new C(i, 1, 2)); many("D", i => new D(i, 1, 2)); many("E", i => new E(i, 1, i));
many("T", i => i % 3 ? i % 3 === 1 ? new T1 : new T2 : new T); many("R1", i => new R1(i % 5 ? null : { i })); many("Arr", i => new Arr(i % 7));
many("Err", i => new Err("m" + i)); many("Th", i => new Th(i)); many("Twice", i => new Twice(i)); many("None", i => new None(i)); many("Early", i => new Early(i));
many("P", i => new P(i)); many("Cap", i => new Cap(i)); many("Old", i => new Old(i)); many("G", i => new G(i));
{   /* only numbers are read: nothing needs the object */
    let s = 0;
    for (let i = 0; i < 20000; i++) { const b = new B(i, i & 7, 2), e = new E(1, 2, i); s = (s + b.sum() + b.t + e.q + new P(i).p) | 0; }
    print(s);
}
{   /* the parent, the prototype and new.target change after the code was made */
    class X { constructor() { this.a = 1; } }
    class Y { constructor() { this.b = 2; } }
    class Z extends X { constructor() { super(); this.c = 3; } hi() { return "Z"; } }
    const mk = () => new Z, out = [];
    for (let i = 0; i < 6000; i++) {
        if (i === 2000) Object.setPrototypeOf(Z, Y);
        if (i === 3000) Z.prototype.c2 = 1;
        if (i === 4000) Object.setPrototypeOf(Z.prototype, { hi2: 1 });
        const z = mk();
        if (i % 1000 === 999) out.push(show(z), z.c2, z.hi2, z.hi());
    }
    print(out.join(" "));
    let r = [];
    for (let i = 0; i < 3000; i++) { const o = Reflect.construct(B, [i, 2, 3], i & 1 ? D : Map); if (i > 2997) r.push(Object.getPrototypeOf(o) === (i & 1 ? D : Map).prototype, o.x, o.t); }
    print(r.join());
}
{   /* the parent's code calls something that looks at the half-made object, or throws there */
    let seen = [], at = 2500;
    class Q { constructor(i) { this.i = i; this.init(i); } init() { } }
    class S extends Q { f = 1; constructor(i) { super(i); this.g = 2; } init(i) { if (i === at) { seen.push(show(this)); } if (i === at + 5) throw new RangeError("init"); } }
    let c = 0;
    for (let i = 0; i < 4000; i++) try { c += new S(i).g; } catch (e) { seen.push(e.name, i); }
    print(c, seen.join());
    let e;
    for (let i = 0; i < 2000; i++) try { new S(at + 5); } catch (x) { e = x; }
    print(e.stack.split("\n").slice(0, 3).map(l => l.replace(/\(.*[\\/]/, "(").trim()).join(" | "));
}
