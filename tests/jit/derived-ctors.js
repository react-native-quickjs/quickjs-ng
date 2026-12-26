/* Constructors of derived classes called from places that see many of them: without the interpreter's frame, new.target comes in the place of `this`. */
const out = [];
class P { constructor(x, y, z) { this.x = x; this.y = y; this.z = z; } get sum() { return this.x + this.y; } }
class A extends P { constructor(x, y, z) { super(x, y, z); } }
class B extends P { constructor(x, y, z) { super(x, y, z); this.b = x; this.b2 = y; this.b3 = z; this.b4 = 1; this.b5 = 2; } }
class C extends P { }                                               /* none written */
class D extends B { constructor(...a) { super(...a); this.d = a.length; } }
class E extends A { q = 7; #p = 8; constructor(x, y) { super(x, y, 3); this.e = this.#p; } }
class F extends P { constructor(x) { if (x % 2) super(x, 1, 1); else super(1, x, 2); this.n = new.target.name; } }
class G extends F { }
class H extends P { constructor(x) { super(x, 0, 0); if (x % 5 === 0) return { x: 9, sum: 9 }; } }
class I extends P { constructor(x) { if (x === 77) throw new RangeError('at ' + x); super(x, x, x); } }
class J extends P { constructor(x) { if (x % 50 === 3) return; super(x, 1, 2); } }        /* no super(): a ReferenceError */
class K extends P { constructor(x) { super(x, 1, 2); if (x % 60 === 7) super(x); } }      /* twice */
class L extends Array { constructor(n) { super(n % 4); this.l = n; } }
class M extends Error { constructor(m) { super('m' + m); this.m = m; } }
class N extends P { constructor(x, y = x + 1, z) { const f = () => super(x, y, z); f(); this.g = () => this.x + new.target.name.length; } }
class O extends N { }
const all = [A, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P];
const seen = new Map();
function make(K, i) { return new K(i, i + 1, i + 2); }
for (let i = 0; i < 40000; i++) {
    const K = all[i % all.length], k = (i / all.length | 0) % 200;
    let r;
    try {
        const o = make(K, k);
        r = Object.keys(o).length * 1000 + (o.sum | 0) + (o.g ? o.g() : 0) + (o.n ? o.n.charCodeAt(0) : 0) + (Object.getPrototypeOf(o) === K.prototype ? 5 : 0);
    } catch (e) { r = e.name + ':' + (e.name === 'RangeError' ? e.message : ''); }
    seen.set(K.name + r, (seen.get(K.name + r) || 0) + 1);
}
let h = 0;
for (const [k, n] of seen) { for (let i = 0; i < k.length; i++) h = Math.imul(h, 31) + k.charCodeAt(i) | 0; h = Math.imul(h, 31) + n | 0; }
out.push(seen.size, h);
/* called without `new`, and through Reflect.construct with another new.target */
let bad = 0;
for (let i = 0; i < 3000; i++) { try { all[i % 8](1); } catch (e) { bad += e instanceof TypeError; } try { all[i % 8].call({}, 1); } catch (e) { bad += e instanceof TypeError; } }
out.push(bad);
let rc = 0;
for (let i = 0; i < 20000; i++) { const o = Reflect.construct(all[i % 7], [i, 2, 3], all[(i + 1) % 7]); rc += (o instanceof all[(i + 1) % 7]) + (o.x | 0) + (o.n === all[(i + 1) % 7].name); }
out.push(rc);
/* the class is derived from again after its code was made; its parent changes; its prototype changes */
const mk = (K, n) => { let s = 0; for (let i = 0; i < n; i++) s += Object.keys(new K(i, 1, 2)).length; return s; };
out.push(mk(B, 5000));
class B2 extends B { constructor(a, b, c) { super(a, b, c); this.zz = 1; } }
out.push(mk(B2, 5000), mk(B, 5000));
class P2 { constructor(x) { this.only = x; } }
Object.setPrototypeOf(B, P2);
out.push(mk(B, 3000), mk(B2, 3000));
Object.setPrototypeOf(A, null);
try { mk(A, 1); } catch (e) { out.push(e.name); }
function stack() { class S extends P { constructor(d) { super(1, 2, 3); this.k = d ? new S(d - 1) : (() => { throw new Error('deep'); })(); } } try { new S(3); } catch (e) { return e.message + (e.stack.match(/S/g) || []).length; } }
let st; for (let i = 0; i < 500; i++) st = stack();
out.push(st.slice(0, 4));
(globalThis.print || console.log)(out.join(' '));
