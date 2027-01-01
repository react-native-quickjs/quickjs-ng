// Two objects may have the same names and blocks of different sizes. What an addition to the larger one led to is not repeated on the smaller one.
function large() { const o = {}; o.a = 1; o.b = 2; o.c = 3; o.d = 4; o.e = 5; o.f = 6; o.g = 7; o.h = 8; return o }
function empty(grow) { const o = {}; if (grow) { o.a = 1; o.b = 2; o.c = 3; o.d = 4; o.e = 5; o.f = 6; o.g = 7; o.h = 8 } return o }
const names = ["p", "q", "r", "s", "t", "u", "v", "w"];
const from = {}; for (const n of names) from[n] = n;
class Base { constructor(o) { return o } }
class Private extends Base {
    #p = 1; #q = 2; #r = 3; #s = 4; #t = 5; #u = 6; #v = 7;
    static sum(o) { return o.#p + o.#q + o.#r + o.#s + o.#t + o.#u + o.#v }
}
class Fields extends Base { p = "p"; q = "q"; r = "r"; s = "s"; t = "t"; u = "u"; v = "v"; w = "w" }
const same = (o) => { for (const n of names) if (o[n] !== n) throw Error(`${n} is ${String(o[n])}`) };
let sum = 0;
for (let i = 0; i < 300; i++) { sum += large().h + empty(true).h }
const keep = [];
for (let i = 0; i < 3000; i++) {
    for (const make of [() => empty(false), () => ({}), () => JSON.parse("{}"), () => Object.create(Object.prototype), () => Object.fromEntries([])]) {
        const around = [{ n: i }, { n: i }], a = Object.assign(make(), from), b = new Fields(make()), c = new Private(make()), d = { ...make(), ...from };
        around.push({ n: i }, { n: i });
        same(a); same(b); same(d);
        if (Private.sum(c) !== 28) throw Error("private " + Private.sum(c));
        for (const o of around) if (o.n !== i) throw Error("an object beside it changed");
        if ((i & 63) === 0) keep.push(a, b, c, d);
    }
}
for (const o of keep) if (o.p !== undefined) same(o); else if (Private.sum(o) !== 28) throw Error("private, later");
if (sum !== 300 * 16) throw Error("sum " + sum);
