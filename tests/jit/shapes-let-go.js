// The objects made last do not count the shape they have; what made them holds it. A constructor remembers the shapes of its instances for the last few
// prototypes: when it forgets one, objects that have it keep it as it was.
const collect = globalThis.gc ?? (() => { for (let i = 0; i < 3e5; i++) ({ i }); });
function make() { return function F() { }; }
function forget() { for (let i = 0; i < 8; i++) { const G = make(); new G(); new G(); } }       // the same code, other prototypes
function others() { const l = []; for (let i = 0; i < 30; i++) { const o = {}; o["k" + i] = i; o.z = i; l.push(o); } return l; }
function show(F, x, y) {
    return Object.keys(x).join() + "|" + Object.keys(y).join() + "|" + (Object.getPrototypeOf(x) === F.prototype) + "|" + (x instanceof F) + "|" + y.v + "|" + x.v;
}
// the shape's last holder is gone
function freed() {
    const F = make(); new F(); new F(); collect();
    const x = new F(), y = new F();
    forget();
    others();
    y.v = 2;
    return show(F, x, y);
}
// one object counts the shape, and changes it
const weak = new WeakSet();
function changed(change) {
    const F = make(); new F(); new F(); collect();
    const x = new F(), y = new F();
    weak.add(y);
    forget();
    change(y);
    return show(F, x, y);
}
const added = () => changed(y => Object.defineProperty(y, "v", { value: 2, enumerable: true }));
const moved = () => changed(y => Object.setPrototypeOf(y, null));
function removed() {
    const F = function () { return function F() { this.a = 1; this.b = 2; }; }, H = F(); new H(); new H(); collect();
    const x = new H(), y = new H();
    weak.add(y);
    for (let i = 0; i < 8; i++) { const G = F(); new G(); new G(); }
    delete y.a;
    return show(H, x, y) + "|" + x.a + "|" + x.b;
}
const warm = []; for (let i = 0; i < 3e5; i++) warm[i & 1023] = { i };
for (const f of [freed, added, moved, removed]) {
    const seen = new Set();
    for (let i = 0; i < 60; i++) seen.add(f());
    (globalThis.print ?? console.log)(f.name, [...seen].join(" / "));
}
