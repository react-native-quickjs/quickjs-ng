/* One loop per mechanism of the JIT. Each prints a value; the output must not depend on the mode (see run.sh). */
function run(name, f) {
    let r;
    for (let k = 0; k < 4; k++) {
        try { r = f(k); } catch (e) { r = e.name + ": " + e.message; }
        print(name, k, String(r));
    }
}
const N = 60000;

run("int overflow", () => { let s = 0x7ffffff0; for (let i = 0; i < N; i++) s = s + (i & 1); return s; });
run("minus zero", () => { let z = 0; for (let i = 0; i < N; i++) z = (i % 7 - 3) * 0; return Object.is(z, -0) + "," + 1 / z; });
run("doubles", () => { let s = 0; for (let i = 0; i < N; i++) s += Math.sqrt(i) * 0.5 - Math.floor(i / 3); return s; });
run("shifts", () => { let s = 1; for (let i = 0; i < N; i++) s = (s << 3 ^ s >>> 5) + (i >> 2) | 0; return s; });
run("nan compares", () => { let n = 0; const v = [1, NaN, 2.5, -0]; for (let i = 0; i < N; i++) { const x = v[i & 3]; if (!(x < 2)) n++; if (x >= 2) n += 3; } return n; });

class P { constructor(x, y) { this.x = x; this.y = y; } add(o) { return new P(this.x + o.x, this.y + o.y); } get len() { return this.x * this.x + this.y; } }
class Q extends P { constructor(x) { super(x, 1); this.z = x; } add(o) { return new Q((this.x + o.x) % 100); } }
run("escape", () => { let p = new P(0, 0), d = new P(1, 2); for (let i = 0; i < N; i++) p = p.add(d); return p.x + p.y; });
run("two shapes", () => { let s = 0; const a = [new P(1, 2), new Q(3)]; for (let i = 0; i < N; i++) { a[i & 1] = a[i & 1].add(a[0]); s = (s + a[i & 1].len) % 1e6; } return s; });
run("prototype change", k => {
    function C() { this.v = 1; }
    C.prototype.f = function () { return this.v; };
    const c = new C(); let s = 0;
    for (let i = 0; i < N; i++) { if (i === N / 2) C.prototype.f = function () { return 10 + k; }; s += c.f(); }
    return s;
});
run("change inside a call", () => {
    const h = { g(i) { if (i === N - 5) h.g = () => 1000; return 1; } }; let s = 0;
    for (let i = 0; i < N; i++) s += h.g(i) + h.g(0);
    return s;
});

run("arrays", () => { const a = []; for (let i = 0; i < N; i++) a[i] = i * 2; let s = 0; for (let i = 0; i <= N; i++) s += a[i] ?? 7; return s; });
run("holes", () => { const a = [1, , 3]; let s = ""; for (let i = 0; i < N; i++) { const v = a[i % 3]; if (i > N - 4) s += v; } return s; });
run("typed arrays", () => { const u = new Uint8ClampedArray(8), f = new Float64Array(8), w = new Uint32Array(8); for (let i = 0; i < N; i++) { u[i & 7] = i * 0.37 - 20; f[i & 7] += u[i & 7] / 3; w[i & 7] = -i; } return u + "|" + f + "|" + w; });
run("out of range store", () => { const u = new Int8Array(4); for (let i = 0; i < N; i++) u[i] = i; return u + "," + u[4]; });
run("strings", () => { const t = "héllo wörld"; let h = 0; for (let i = 0; i < N; i++) h = (h * 31 + t.charCodeAt(i % t.length)) | 0; return h + t[2] + t[99]; });

run("callbacks", () => { const a = Array.from({ length: 50 }, (_, i) => i); let s = 0; for (let i = 0; i < N / 50; i++) { s += a.map(x => x + i).filter(x => x % 3 === 0).reduce((p, c) => p + c, 0); a.forEach(x => { s ^= x; }); } return s; });
run("callback on holes", () => { const a = [1, , 2, , 3]; let s = 0; for (let i = 0; i < N / 5; i++) s += a.map(x => x * 2).length + a.filter(() => true).length + (1 in a.map(x => x) ? 100 : 0); return s; });
run("closures", () => { let s = 0; for (let i = 0; i < N; i++) { const add = x => { s += x; }; add(i); } return s; });
run("for-of", () => { const a = [1, 2, 3, 4]; let s = 0; for (let i = 0; i < N / 4; i++) for (const x of a) { if (x === 4) continue; s += x; } return s; });
run("for-of over a changing array", () => { let s = 0; for (let i = 0; i < 2000; i++) { const a = [1, 2]; for (const x of a) { if (a.length < 5) a.push(x + 1); s += x; } } return s; });
run("generator", () => { function* g(n) { let t = 0; for (let i = 0; i < n; i++) t += yield i + t; return t; } let s = 0; const it = g(N); it.next(); for (let i = 0; i < 9000; i++) s += it.next(i & 3).value % 7; return s; });

run("throw and catch", () => { let s = 0; const o = { f(i) { if (i % 1000 === 0) throw new RangeError("at " + i); return 1; } }; for (let i = 0; i < N; i++) { try { s += o.f(i); } catch (e) { s += e.message.length; } finally { s++; } } return s; });
run("null member", () => { let o = { a: { b: 1 } }, s = 0; for (let i = 0; i < N; i++) { if (i === N - 1) o = { a: null }; s += o.a.b; } return s; });
run("deep stack", () => { function f(n) { return n === 0 ? 0 : 1 + f(n - 1); } let s = 0; for (let i = 0; i < 300; i++) s += f(200); return s; });
run("stack overflow", () => { function f(n) { return f(n + 1) + 1; } try { return f(0); } catch (e) { return e instanceof RangeError || e instanceof Error; } });
run("stack trace", () => { function inner(i) { if (i === N) throw new Error("x"); return i; } function outer() { let s = 0; for (let i = 0; i <= N; i++) s += inner(i); return s; } try { outer(); } catch (e) { return e.stack.split("\n").slice(0, 3).map(l => l.trim().split(" ").slice(0, 2).join(" ")).join(";"); } });
run("arguments", () => { function f() { let s = 0; for (let i = 0; i < arguments.length; i++) s += arguments[i]; return s; } let t = 0; for (let i = 0; i < N; i++) t += f(i, 1, 2); return t; });
run("private", () => { class C { #n = 0; inc() { return ++this.#n; } } const c = new C(); let s = 0; for (let i = 0; i < N; i++) s += c.inc(); return s; });
run("valueOf in the middle", () => { let s = 0, seen = 0; const o = { valueOf() { seen++; return 2; } }; for (let i = 0; i < N; i++) s += i > N - 10 ? o : 1; return s + "," + seen; });
run("collect while running", () => { let keep = []; for (let i = 0; i < N; i++) { const o = { i, a: [i, { i }] }; if (i % 97 === 0) keep.push(o); if (keep.length > 50) keep = keep.slice(25); } return keep.reduce((s, o) => s + o.a[1].i - o.i + o.a[0], 0); });

/* calls: up to four targets, arguments that are assigned to or counted, tails */
run("three and four targets", () => { const fs = [x => x + 1, x => x * 2, x => x - 3, x => x ^ 5, x => x | 1]; let s = 0; for (let i = 0; i < N; i++) { s = (s + fs[i % 3](i)) | 0; s = (s + fs[i & 3](i)) | 0; if (i > N - 6) s = (s + fs[i % 5](i)) | 0; } return s; });
run("assigned parameters", () => { function f(a, b) { a = a + b; if (a & 1) b = a; return a * 2 + b; } let s = 0; for (let i = 0; i < N; i++) s = (s + f(i, i & 7)) | 0; return s; });
run("assigned parameter and a caller's value", () => { function g(a) { a = { v: a.v + 1 }; return a.v; } let o = { v: 1 }, s = 0; for (let i = 0; i < N; i++) { s += g(o) + o.v; if (i % 1000 === 0) o = { v: i }; } return s; });
run("missing and extra arguments", () => { function f(a, b, c) { return (a | 0) + (b === undefined ? 10 : b) + (c === undefined ? 100 : c); } let s = 0; for (let i = 0; i < N; i++) s = (s + f(i) + f(i, 1) + f(i, 1, 2, 3)) | 0; return s; });
run("rest parameters", () => { function f(a, ...r) { let t = a; for (let i = 0; i < r.length; i++) t += r[i]; return t; } let s = 0; for (let i = 0; i < N; i++) s = (s + f(i) + f(i, 1) + f(i, 1, 2, 3)) | 0; return s; });
run("a rest array that is kept", () => { const keep = []; function f(...r) { if (r[0] % 5000 === 0) keep.push(r); return r.length; } let s = 0; for (let i = 0; i < N; i++) s += f(i, i + 1, i + 2); return s + "|" + keep.map(r => r.join()).join(";"); });
run("apply with arguments", () => { function sum(a, b, c) { return a + (b || 0) * 2 + (c || 0) * 3; } function w() { return sum.apply(this, arguments); } let s = 0; for (let i = 0; i < N; i++) s = (s + w(i) + w(i, 2) + w(i, 2, 3, 4)) | 0; return s; });
run("a replaced apply", k => { function f(a) { return a; } function w() { return f.apply(this, arguments); } if (k === 2) f.apply = () => 7; let s = 0; for (let i = 0; i < N; i++) { if (i === N - 3 && k === 1) f.apply = () => 1000; s = (s + w(i)) | 0; } return s; });
run("indexed arguments", () => { function f(a, b) { return arguments[0] + arguments[1] + arguments.length + (arguments[5] === undefined ? 1 : 0); } let s = 0; for (let i = 0; i < N; i++) s = (s + f(i, 1) + f(i, 2, 3)) | 0; return s; });
run("tail calls", () => { "use strict"; function g(a, b) { return a * 2 + b; } function f(a) { return g(a, 1); } const o = { v: 3, m(x) { return x + this.v; }, n(x) { return this.m(x); } }; let s = 0; for (let i = 0; i < N; i++) s = (s + f(i) + o.n(i)) | 0; return s; });
run("deep tail recursion", () => { function f(n, t) { return n === 0 ? t : f(n - 1, t + n); } let s = 0; for (let i = 0; i < 40; i++) s += f(5000, i); return s; });
run("recursion", () => { function fib(n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); } return fib(22); });
run("a callee that always throws", () => { function no(i) { throw new TypeError("no " + i); } let s = 0; for (let i = 0; i < 9000; i++) { try { s += no(i & 3); } catch (e) { s += e.message.length; } } return s; });

/* objects that need not exist */
run("fields of a virtual object", () => { let s = 0; for (let i = 0; i < N; i++) { const o = { a: i, b: 2 }; o.a += o.b; o.c = o.a; s = (s + o.c + (o.toString === undefined ? 1 : 0)) | 0; } return s; });
run("methods of a virtual array", () => { let s = 0; for (let i = 0; i < N; i++) { const a = [i]; a.push(i + 1); a.push(3); s = (s + a.pop() + a.length + a[1]) | 0; } return s; });
run("a virtual array that escapes", () => { let last; for (let i = 0; i < N; i++) { const a = [i, 1]; a.push(2); if (i % 777 === 0) last = a; } return last.join() + last.length; });
run("virtual object in an exit", () => { let s = 0, big = 1; for (let i = 0; i < N; i++) { const o = { x: i, y: { z: big } }; if (i === N - 2) big = 1.5; s += o.x * o.y.z; } return s; });

/* classes */
run("class fields", () => { class A { x = 1; y = "s"; z = null; constructor(v) { this.v = v; } } class B extends A { w = 2; constructor(v) { super(v); this.u = this.x + this.w; } } let s = 0; for (let i = 0; i < N; i++) { const a = new A(i), b = new B(i); s = (s + a.x + a.v + b.u + b.y.length) | 0; } return s; });
run("computed class fields", () => { let n = 0; class A { id = n++; list = []; } let s = 0, last; for (let i = 0; i < N; i++) { last = new A(); last.list.push(i); s = (s + last.id + last.list[0]) | 0; } return s; });
run("private fields and methods", () => { class A { #a = 1; #b; constructor(b) { this.#b = b; } #sum() { return this.#a + this.#b; } get v() { return this.#sum(); } set(o) { this.#a = o.#b; return this; } static is(o) { return #a in o; } } let s = 0; const k = new A(5); for (let i = 0; i < N; i++) { const o = new A(i); s = (s + o.set(k).v + (A.is(i & 1 ? o : k) ? 1 : 0)) | 0; } return s; });
run("a private field that is not there", () => { class A { #p = 1; static get(o) { return o.#p; } } const a = new A(); let s = 0; for (let i = 0; i < N; i++) s += A.get(i === N - 1 ? {} : a); return s; });
run("two classes from one source", () => { const mk = () => class { #p; constructor(p) { this.#p = p; } get() { return this.#p; } }; const A = mk(), B = mk(); let s = 0; for (let i = 0; i < N; i++) s = (s + (i & 1 ? new A(i) : new B(1)).get()) | 0; return s; });
run("getter on this", () => { class A { constructor() { this.n = 1; } get twice() { return this.n * 2; } f() { this.n = (this.n + this.twice) % 1000; return this.twice; } } const a = new A(); let s = 0; for (let i = 0; i < N; i++) s += a.f(); return s; });

/* stores */
run("adding to an object that refuses", () => { "use strict"; let s = 0; for (let i = 0; i < N; i++) { const o = { a: 1 }; if (i === N - 4) Object.preventExtensions(o); try { o.b = i; } catch (e) { s += 1e6; } s = s + (o.b === undefined ? 1 : 0); } return s; });
run("a setter that comes late", () => { function C() { this.a = 1; } let hits = 0; for (let i = 0; i < N; i++) { if (i === N - 3) Object.defineProperty(C.prototype, "b", { set(v) { hits += v; }, configurable: true }); const o = new C(); o.b = 2; } return hits; });
run("two names of one global", () => { globalThis.gg = 0; let s = 0; for (let i = 0; i < N; i++) { gg = i & 7; s += globalThis.gg; globalThis.gg = i & 3; s += gg; } return s; });
var gcount = 0, gobj = null;
run("globals", () => { for (let i = 0; i < N; i++) { gcount = gcount + 1; if (i % 100 === 0) gobj = { i }; } return gcount + "," + gobj.i; });
run("captured counters", () => { let n = 0, o = null, d = 0.5; const f = i => { n++; d += 0.25; if (i % 50 === 0) o = { i }; return n; }; let s = 0; for (let i = 0; i < N; i++) s = (s + f(i)) | 0; return s + "," + n + "," + o.i + "," + d; });
run("one variable, two closures", () => { let v = 0; const set = x => { v = x; }, get = () => v; let s = 0; for (let i = 0; i < N; i++) { set(i); s = (s + get()) | 0; } return s; });

/* loops and numbers */
run("counting down", () => { let s = 0; for (let i = N; i > 0; i--) s += i & 3; for (let i = N; i-- > 0;) s ^= i; return s; });
run("a counter that wraps", () => { let i = 0x7fffffff - 100, s = 0; for (let k = 0; k < N; k++) { i++; s += i & 1; } return i + "," + s; });
run("remainder by a constant", () => { let s = 0; for (let i = -N; i < N; i++) s = (s * 3 + i % 7 + i % 8 + i % 1 + i % -5) | 0; return s + "," + Object.is(-7 % 7, -0); });
run("a loop variable that changes kind", () => { let x = 0; for (let i = 0; i < N; i++) { x = i < N / 2 ? x + 1 : x + 0.5; } let y; for (let i = 0; i < N; i++) y = y === undefined ? 1.5 : y + 1; return x + "," + y; });
run("shapes under a branch", () => { const a = [{ p: 1 }, { q: 0, p: 2 }, { r: 0, q: 0, p: 3 }]; let s = 0; for (let i = 0; i < N; i++) if (i & 1) s += a[i % 3].p; return s; });
run("a large switch", () => { function f(i) { switch (i) { case 0: return 5; case 1: return 6; case 2: return 9; case 70: return 1; default: return i & 1; } } let src = "switch (i) {"; for (let i = 0; i < 90; i++) src += "case " + i + ": s += " + i * 3 + "; break;"; const g = new Function("i", "let s = 0; " + src + "} return s;"); let s = 0; for (let i = 0; i < N; i++) s = (s + g(i % 95) + f(i % 71)) | 0; return s; });
run("values alive across a collection", () => { let s = 0; function mk(i) { return { a: "k" + i, b: [i] }; } for (let i = 0; i < N; i++) { const p = mk(i), q = mk(i + 1), r = mk(i + 2); s = (s + p.a.length + q.b[0] + r.b[0] + p.b[0]) | 0; } return s; });
