// o["name"] and o[name] with a name that is always the same: reads, stores that add and stores that change, and everything that can stand in the way.
const out = [], name = "foo", other = "bar";
function note(s) { if (s !== out[out.length - 1]) out.push(s); }
function make(v) { var name = "foo", ret = {}; ret[name] = v; return ret; }
function two(v) { const o = {}; o["a"] = v; o["b"] = v + 1; o["a"] += o["b"]; return o; }
function get(o) { return o["foo"]; }
function put(o, v) { o["foo"] = v; return o; }
function strictPut(o, v) { "use strict"; o["foo"] = v; return o; }
function outer(o, v) { o[name] = v; o[other] = v * 2; return o[name] + o[other]; }
function number(o) { return o["7"] + o["length"]; }
class P { get foo() { return "getter"; } set foo(v) { this.seen = v; } }
const frozen = Object.freeze({ foo: 1 }), sealed = Object.preventExtensions({ x: 1 }), dict = { foo: 3 };
for (let k = 0; k < 2000; k++) dict["k" + k] = k;
for (let k = 0; k < 2000; k += 2) delete dict["k" + k];
const list = [{ foo: 1 }, { x: 1, foo: 2 }, { y: 1 }, Object.create({ foo: "inherited" }), new P, dict, [1, 2], "text", 5, new Proxy({}, { get: (_, n) => "proxy " + String(n), set: () => true }), function foo() {}];
for (let k = 0; k < 600; k++) {
    note(JSON.stringify([make(k & 1), two(k & 1), outer({}, 3), outer({ bar: 1 }, 4)]) + number([1, 2, 3, 4, 5, 6, 7, 8]));
    note(k < 300 ? "" + get(list[0]) : list.map(get).map(String).join());
    if (k < 300) put({}, k), strictPut({ x: 1 }, k);
}
for (const f of [put, strictPut]) for (const o of [{}, { foo: 1 }, new P, frozen, sealed, dict, [1], null, 5, "s", Object.create(frozen), Object.create({ foo: 1 })]) {
    let r; try { r = JSON.stringify(f(o, 9)).slice(0, 60) + (o === dict ? dict.foo : "") + (o && o.seen); } catch (e) { r = e.name; } note(f.name + " " + r);
}
// a setter that comes later stands in the way of a store that was adding a property
for (let k = 0; k < 400; k++) {
    if (k === 300) Object.defineProperty(Object.prototype, "foo", { set(v) { out.push("setter " + v); }, get() { return "from the prototype"; }, configurable: true });
    if (k === 303) delete Object.prototype.foo;
    note(Object.keys(make(1)).join() + Object.keys(put({}, 2)).join() + get({}));
}
note(String(get(Object.defineProperty({}, "foo", { get: () => "own getter" }))) + get(Object.create(null, { foo: { value: 1 } })));
(typeof print === "function" ? print : console.log)(out.join("\n"));
