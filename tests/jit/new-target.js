// A function that asks for new.target, hot, called with and without `new`: directly, inlined and through Reflect.construct.
function F(a) { if (!new.target) throw new Error("called without new"); a--; this.a = a; }
function G() { return new.target === undefined ? "call" : new.target === G ? "new" : "other"; }
function kind(...a) { return a[0]; }
function H() { this.k = new.target === H; kind(new.target); }
class Other {}
function byNew() { return new F(1e6).a; }
let n = 0, kinds = {};
for (let k = 0; k < 20000; k++) {
    n += byNew();
    const s = G();
    kinds[s] = (kinds[s] ?? 0) + 1;
    if (!new H().k) throw new Error("new H, turn " + k);
    const o = Reflect.construct(H, [], Other);
    if (o.k || !(o instanceof Other)) throw new Error("another new.target, turn " + k);
}
let threw = 0;
for (let k = 0; k < 100; k++) try { F(k); } catch { threw++; }
console.log(n, JSON.stringify(kinds), threw);
