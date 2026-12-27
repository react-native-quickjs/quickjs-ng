// Functions that pass their arguments on, called through Reflect.apply and Reflect.construct, which own the array: a callee that assigns to its
// parameters or gathers them must not write into it.
const { apply, construct } = Reflect;
let target = function (a) { return a; };
function f() { return target.apply(null, arguments); }
function rest(...r) { return target(...r); }
function viaCall() { return target.call(...arguments); }
class B { constructor(a) { this.a = a; } }
let Base = B;
class D extends B {}
function top(g, x, y) { return apply(g, null, [x, y]); }
const x = { k: 1 }, y = { k: 2 };
for (let i = 0; i < 3e5; i++) { top(f, x, y); top(rest, x, y); construct(D, [x, y]); }
let bad = 0;
for (let round = 0; round < 20; round++) {
    const kept = [];
    for (let i = 0; i < 300; i++) {
        target = new Function("...a", "return a;");
        kept.push(top(f, x, y), top(rest, x, y));
        target = new Function("a", "b", "a = [b]; b = 1; return [this, a[0]];");
        const r = top(i & 1 ? f : rest, x, y);
        if (r[1] !== y) bad++;
        Object.setPrototypeOf(D, class { constructor(...a) { this.a = a; } });
        const o = construct(D, [x, y]);
        if (o.a.length !== 2 || o.a[0] !== x || o.a[1] !== y) bad++;
        kept.push(o.a);
    }
    const fill = [];
    for (let i = 0; i < 20000; i++) fill.push([i, i]);
    for (const a of kept) if (!Array.isArray(a) || a.length !== 2 || a[0] !== x || a[1] !== y) bad++;
}
print(bad ? "FAIL " + bad : "ok", x.k, y.k);
