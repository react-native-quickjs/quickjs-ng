/* A store that adds a property is replayed from a table that all sites share, by the receiver's shape and the name. The receivers of these
   sites have more shapes than an entry of a site, a set of the table, or the whole table can hold. */
import { assert } from "./assert.js";

class Base {
    constructor(a) {
        this.a = a;
        this.b = a + 1;
        this.c = "c" + a;
        this.d = null;
    }
}

function family(n) {
    const list = [];
    for (let i = 0; i < n; i++)
        list.push(class extends Base { constructor(a) { super(a); this["own" + i] = i; } });
    return list;
}

function check(list, rounds) {
    for (let r = 0; r < rounds; r++) {
        for (let i = 0; i < list.length; i++) {
            const o = new list[i](i * r);
            assert(Object.keys(o).join(), "a,b,c,d,own" + i);
            assert(o.a === i * r && o.b === i * r + 1 && o.c === "c" + i * r && o.d === null && o["own" + i] === i);
            assert(Object.getPrototypeOf(o), list[i].prototype);
        }
    }
}

const few = family(3), many = family(700);
check(few, 50);
check(many, 4);

/* a field defines what a constructor's store sets: the same shape and name in both, but only the store asks the prototypes */
const defined = [], stored = [];
for (let i = 0; i < 40; i++) {
    const proto = class {};
    defined.push(class extends proto { x = i; });
    stored.push(class extends proto { constructor() { super(); this.x = i; } });
}
for (let r = 0; r < 20; r++) {
    for (let i = 0; i < 40; i++) {
        assert(new defined[i]().x, i);
        assert(new stored[i]().x, i);
    }
}

/* a setter, or a read-only property, that appears on a prototype stops every replay of the store and none of the definition */
let calls = 0;
for (const c of [defined[7], stored[7]])
    Object.defineProperty(Object.getPrototypeOf(c.prototype), "x", { set(v) { calls++; }, get() { return "set"; }, configurable: true });
Object.defineProperty(Object.getPrototypeOf(stored[8].prototype), "x", { value: "fixed", writable: false });
for (let r = 0; r < 20; r++) {
    assert(new defined[7]().x, 7);
    assert(new stored[7]().x, "set");
    let threw = false;
    try { new stored[8](); } catch (e) { threw = e instanceof TypeError; }
    assert(threw);
    assert(new stored[9]().x, 9);
}
assert(calls, 20);

Object.defineProperty(Base.prototype, "b", { set(v) { this.late = v; }, configurable: true });
for (let r = 0; r < 3; r++) {
    for (const c of few.concat(many.slice(0, 200))) {
        const o = new c(5);
        assert(Object.keys(o).slice(0, 4).join(), "a,late,c,d");
        assert(o.late, 6);
    }
}

/* an object that cannot be extended takes no new property, whatever its shape */
function put(o) { "use strict"; o.fresh = 1; return o; }
for (let r = 0; r < 50; r++)
    assert(put({ k: r }).fresh, 1);
for (const o of [Object.preventExtensions({ k: 1 }), Object.freeze({ k: 1 })]) {
    let threw = false;
    try { put(o); } catch (e) { threw = e instanceof TypeError; }
    assert(threw && !("fresh" in o));
}
