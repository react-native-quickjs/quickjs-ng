/* super calls from classes of several parents, a changed parent, a proxy and null as the parent */
class A { v(x) { return x + 1; } get g() { return "A" + this.n; } constructor() { this.n = 1; } }
class B extends A { v(x) { return super.v(x) * 2; } get g() { return "B" + super.g; } }
class C extends B { v(x) { return super.v(x) + 3; } get g() { return "C" + super.g; } }
class D extends A { v(x) { return super.v(x) - 1; } }
const os = [new A(), new B(), new C(), new D()]; let s = 0;
for (let i = 0; i < 8000; i++) s += os[i & 3].v(i); print(s, os.map(o => o.g).join());
const lit = { v(x) { return super.v ? super.v(x) : "none"; } }; let r;
for (let i = 0; i < 900; i++) { if (i === 300) Object.setPrototypeOf(lit, os[1]); if (i === 600) Object.setPrototypeOf(lit, null); try { r = lit.v(i); } catch (e) { r = e.name; } if (i % 299 < 2) print(i, r); }
Object.setPrototypeOf(lit, new Proxy(os[2], { get(t, k) { return k === "v" ? () => "proxy" : t[k]; } })); for (let i = 0; i < 300; i++) r = lit.v(1); print(r);
Object.setPrototypeOf(C.prototype, D.prototype); for (let i = 0; i < 900; i++) r = os[2].v(i); print(r, os[2].g);
const own = new Proxy(lit, { getPrototypeOf() { return os[0]; } }); print(own.v(4));
