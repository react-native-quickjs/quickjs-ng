/* A class whose first objects hold integers and the later ones decimals, a getter or a symbol: the code that reads, writes and makes them has met
   the first kind, and then finds both. */
import { assert } from "./assert.js";

const create = () => function () { this.init.apply(this, arguments); };
function classes() {
    const made = [];
    for (let k = 0; k < 6; k++) {
        const C = create();
        C.prototype = { x: 0, y: 0, z: 0, init(x, y, z) { this.x = x ? x : 0; this.y = y ? y : 0; this.z = z ? z : 0; } };
        made.push(C);
    }
    return made;
}
const sum = o => o.x + o.y + o.z;
const move = (o, d) => { o.x += d; o.y += d; o.z += d; return o; };
for (const late of [0.5, 2 ** 40, -0.25]) {
    const all = classes(), old = [];
    for (let i = 0; i < 300; i++)
        old.push(new all[i % all.length](i, 1, 2));
    for (let i = 0; i < 300; i++)
        assert(sum(old[i]), i + 3);
    for (let i = 0; i < 4000; i++) {
        const o = new all[i % all.length](i, late, 2);
        assert(sum(o), i + late + 2);
        assert(sum(move(o, 1)), i + late + 5);
        if (i % 7 === 0) {
            const p = old[i % 300], was = sum(p);
            assert(sum(move(p, late)), was + late + late + late);
            move(p, -late);
        }
    }
}

/* ... and by way of its prototype, or a property that is no plain value */
function Point(x, y) { this.x = x; this.y = y; }
const points = [];
for (let i = 0; i < 2000; i++) {
    const p = new Point(i, -i);
    if (i === 500)
        Object.defineProperty(p, "x", { get() { return 77; }, configurable: true, enumerable: true });
    if (i === 900)
        p.y = Symbol.iterator;
    if (i === 1200)
        p.y = 12345678901234567890n;
    points.push(p);
}
for (let i = 0; i < 2000; i++) {
    assert(points[i].x, i === 500 ? 77 : i);
    assert(points[i].y, i === 900 ? Symbol.iterator : i === 1200 ? 12345678901234567890n : -i);
}

/* an object becomes a prototype while reads of its properties are remembered */
const base = { a: 1, b: "two" }, read = o => o.a;
for (let i = 0; i < 100; i++)
    assert(read(base), 1);
const heir = Object.setPrototypeOf({ c: 3 }, base);
for (let i = 0; i < 100; i++) {
    assert(read(heir), 1 + i);
    base.a++;
}
assert(heir.b, "two");
