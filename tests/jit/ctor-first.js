// The first call of a constructor that already has code goes through the entry of functions without code. A constructor that gives an
// object back, or that has to be finished by the interpreter, must not take a reference of that object away.
class Point { constructor(x) { this.x = x; } }
// too much code to be made part of its callers
class Given {
    constructor(o, i) {
        this.f0 = (o.x * 3 + i) % 7; this.g0 = o.x + i * 0;
        this.f1 = (o.x * 4 + i) % 8; this.g1 = o.x + i * 1;
        this.f2 = (o.x * 5 + i) % 9; this.g2 = o.x + i * 2;
        this.f3 = (o.x * 6 + i) % 10; this.g3 = o.x + i * 3;
        this.f4 = (o.x * 7 + i) % 11; this.g4 = o.x + i * 4;
        this.f5 = (o.x * 8 + i) % 12; this.g5 = o.x + i * 5;
        return o;
    }
}
class Base { constructor(a, b) { this.a = a; this.b = b; } }
class Sub extends Base { constructor(a, b, c) { super(a, b); this.c = c; } }
const make = [
    class A extends Given { constructor(o, i) { super(o, i); } },
    class B extends Given { constructor(o, i) { super(o, i); } },
];
function churn() {
    let last = null;
    for (let i = 0; i < 30000; i++)
        last = { x: i, next: { last: i } };
    return last;
}
const old = [];
for (let i = 0; i < 40; i++)
    old.push({ p: new Point(i) });
churn();
function given(i) { return new Given(old[i % 40].p, i); }
function derived(i) { return new make[i & 1](old[i % 40].p, i); }
function sub(i) { return new Sub(new Point(i), i, new Point(i + 1)); }
let bad = 0;
const subs = [];
for (let r = 0; r < 300; r++) {
    const g = given(r), d = derived(r), s = sub(r);
    if (g !== old[r % 40].p || d !== g)
        bad++;
    if (r < 20)
        subs.push(s);
    if (r < 3)
        churn();
}
churn();
for (let i = 0; i < 40; i++)
    if (old[i].p.x !== i || Object.keys(old[i].p).join() !== "x")
        bad++;
for (let i = 0; i < 20; i++)
    if (subs[i].a.x !== i || subs[i].b !== i || subs[i].c.x !== i + 1)
        bad++;
print(bad);
