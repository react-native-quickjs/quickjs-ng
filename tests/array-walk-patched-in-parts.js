// Compiled code that walks arrays goes on when Array.prototype gets or changes a method, and stops relying on the engine's iterator when that is changed.
function same(a, b, what) { if (String(a) !== String(b)) throw Error(what + ": " + a + " instead of " + b); }
const list = [1, 2, 3, 4];
function walk(a) { let s = 0; for (const x of a) s += x; return s; }
function spread(a) { return [0, ...a].length; }
function parts(a) { const [x, y] = a; return x * 10 + y; }
function pass(...a) { return a.length; }
function all(what, w, sp, pa, ps) {
    for (let i = 0; i < 3000; i++) {
        same(walk(list), w, what + ", for-of"); same(spread(list), sp, what + ", spread");
        same(parts(list), pa, what + ", pattern"); same(pass(...list), ps, what + ", arguments");
    }
}
const AP = Array.prototype, IP = Object.getPrototypeOf([][Symbol.iterator]()), BP = Object.getPrototypeOf(IP);
all("untouched", 10, 5, 12, 4);
AP.splice; AP.copyWithin; AP.extra = 1; AP.extra = 2; AP.pop = AP.pop; delete AP.extra;
Object.defineProperty(AP, "first", { get() { return this[0]; }, configurable: true });
IP.extra = 1; delete IP.extra;
all("other properties", 10, 5, 12, 4);

const values = AP[Symbol.iterator];
AP[Symbol.iterator] = function* () { yield 5; yield 6; };
all("another iterator", 11, 3, 56, 2);
AP[Symbol.iterator] = values;
all("the old one", 10, 5, 12, 4);
Object.defineProperty(AP, Symbol.iterator, { get() { return function* () { yield 7; yield 1; }; }, configurable: true });
all("a getter", 8, 3, 71, 2);
Object.defineProperty(AP, Symbol.iterator, { value: values, writable: true, configurable: true });
all("the old one after a getter", 10, 5, 12, 4);

const next = IP.next;
IP.next = function () { const r = next.call(this); if (!r.done) r.value += 1; return r; };
all("another next", 14, 5, 23, 4);
IP.next = next;
all("the old next", 10, 5, 12, 4);

for (const [p, what] of [[IP, "the iterators' prototype"], [BP, "the one behind it"], [Object.prototype, "Object.prototype"]]) {
    let n = 0;
    Object.defineProperty(p, "return", { value() { n++; return {}; }, configurable: true, writable: true });
    for (let i = 0; i < 3000; i++) parts(list);
    same(n, 3000, "return on " + what);
    delete p.return;
    for (let i = 0; i < 3000; i++) parts(list);
    same(n, 3000, "no return on " + what);
}
const holes = [1, , 3];
function sum(a) { let s = 0; for (const x of a) s += x === undefined ? 100 : x; return s; }
for (let i = 0; i < 3000; i++) same(sum(holes), 104, "a hole");
AP[1] = 5;
for (let i = 0; i < 3000; i++) same(sum(holes), 9, "an element of the prototype");
delete AP[1];
for (let i = 0; i < 3000; i++) same(sum(holes), 104, "a hole again");
