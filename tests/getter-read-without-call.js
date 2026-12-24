/* A getter that only returns a field gives the same value whether it is read without a call, called, or called again. */
import { assert } from "./assert.js";

class P {
    #z = 3;
    constructor(x) { this._x = x; }
    get x() { return this._x; }
    get z() { return this.#z; }
    set z(v) { this.#z = v; }
    get gone() { return this._gone; }
    get deep() { return this.x; }
}
const read = (o) => o.x, readz = (o) => o.z, gone = (o) => o.gone, deep = (o) => o.deep;
const getx = Object.getOwnPropertyDescriptor(P.prototype, "x").get;
const getz = Object.getOwnPropertyDescriptor(P.prototype, "z").get;

/* never called by name, many times: the getter keeps its first program */
const p = new P(1);
for (let i = 0; i < 100; i++) {
    p._x = i;
    assert(read(p), i, "x");
    p.z = -i;
    assert(readz(p), -i, "z");
    assert(gone(p), undefined, "a field that is not there");
    assert(deep(p), i, "through another getter");
}
p._gone = "back";
assert(gone(p), "back", "the field that came");

/* the field becomes an accessor, one of the prototype, and is deleted */
let n = 0;
const q = new P(5);
assert(read(q), 5, "x before");
Object.defineProperty(q, "_x", { get() { n++; return "own " + n; }, configurable: true });
assert(read(q), "own 1", "own accessor");
assert(read(q), "own 2", "own accessor again");
delete q._x;
assert(read(q), undefined, "deleted");
P.prototype._x = "proto";
assert(read(q), "proto", "of the prototype");
delete P.prototype._x;

/* receivers of other kinds; the calls give the getter its second program */
assert(getx.call({ _x: 7 }), 7, "plain object");
assert(getx.call(Object.assign([], { _x: 8 })), 8, "array");
assert(getx.call(new Proxy({ _x: 9 }, {})), 9, "proxy");
assert(getx.call("s"), undefined, "string");
let thrown = 0;
for (const v of [undefined, null]) {
    try { getx.call(v); } catch (e) { thrown += e instanceof TypeError; }
    try { getz.call({}); } catch (e) { thrown += e instanceof TypeError; }
}
assert(thrown, 4, "receivers that have no field");
for (let i = 0; i < 100; i++) {
    p._x = i;
    assert(read(p), i, "x after calls");
    p.z = i;
    assert(readz(p), i, "z after calls");
}

/* a getter that is running while its second program is made: the field it reads is a getter that reads it again */
class R {
    constructor(d) { this.d = d; }
    get v() { return this.w; }
}
Object.defineProperty(R.prototype, "w", { get() { return this.d === 0 ? "end" : new R(this.d - 1).v; }, configurable: true });
for (let i = 0; i < 6; i++)
    assert(new R(i).v, "end", "nested " + i);
Object.defineProperty(R.prototype, "w", { value: "plain" });
for (let i = 0; i < 6; i++)
    assert(new R(i).v, "plain", "after the nested calls");

/* the getter is replaced and the old one is collected */
for (let i = 0; i < 50; i++) {
    const make = new Function("n", "return { ['_f' + n]: n, get f() { return this['_f' + n]; }, g: n, get h() { return this.g; } }");
    const o = make(i);
    assert(o.f + o.h, 2 * i, "made getters");
    Object.defineProperty(o, "h", { get() { return -this.g; } });
    assert(o.h, -i, "replaced getter");
}
