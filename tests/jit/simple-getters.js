// getters that only return a member, private and not, found for one class and then for others; functions of Math that are replaced while compiled code uses them
class A {
    #p; q; r;
    constructor(p) { this.#p = p; this.q = p + 1; }
    get p() { return this.#p; }
    get q2() { return this.q; }
    get none() { return this.absent; }
}
class B extends A { constructor(p) { super(p); this.extra = 1; } }
class C extends A { constructor(p) { super(p); this.e2 = 1; this.e3 = 2; } }
class D extends A { get p() { return 1000; } }
function sum(list) {
    let s = 0;
    for (let i = 0; i < list.length; i++) {
        const o = list[i];
        s += o.p + o.q2 + (o.none === undefined ? 1 : 5);
    }
    return s;
}
const mono = [], poly = [];
for (let i = 0; i < 40; i++) { mono.push(new A(i)); poly.push(new [A, B, C, D][i & 3](i)); }
let t = 0;
for (let i = 0; i < 3000; i++) t += sum(mono);
print(t);
for (let i = 0; i < 3000; i++) t += sum(poly);
print(t);
// the member turns into something else
mono[3].q = 1.5; mono[4].q = 'x'; mono[5].absent = 7;
print(sum(mono));
try { sum([Object.create(A.prototype)]); } catch (e) { print(e.constructor.name); }
Object.defineProperty(A.prototype, 'q2', { get() { return -1; } });
print(sum(poly));

function len(x, y) { return Math.sqrt(x * x + y * y) + Math.max(x, y); }
let u = 0;
for (let i = 0; i < 30000; i++) u += len(i, 2);
print(u);
const real = Math.sqrt;
Math.sqrt = x => -x;
print(len(3, 4));
for (let i = 0; i < 3000; i++) u += len(i, 2);
print(u);
Math.sqrt = real;
print(len(3, 4));
delete Math.max;
try { len(1, 2); } catch (e) { print(e.constructor.name); }
{
    // another object under the same name
    const saved = globalThis.Math;
    globalThis.Math = { sqrt: x => 10, max: () => 1 };
    print(len(3, 4));
    globalThis.Math = saved;
}
function pick(o, v) { return o.abs(v); }
for (let i = 0; i < 20000; i++) u += pick(Math, -i);
print(u, pick({ abs: v => 'mine' + v }, 2), pick(Math, -3));
