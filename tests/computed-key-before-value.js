import { assert } from "./assert.js";

// A computed name of an object literal becomes a key before the value is evaluated, and only once.
let log = [], value = "bad";
const key = { toString() { log.push("key"); value = "ok"; return "p" } };
assert({ [key]: value }.p, "ok");
assert(log.join(), "key");
const next = () => (log.push("value"), 1);
log = [];
({ [key]: next(), [key]: next() });
assert(log.join(), "key,value,key,value");
const symbol = Symbol("s"), o = { [symbol]: 1, [1.5]: 2, [-0]: 3, [1n]: 4, ["a" + 1]: 5, [null]: 6, [symbol]() {}, ["fn"]: () => 1 };
assert(Reflect.ownKeys(o).map(String).join(), "0,1,1.5,a1,null,fn,Symbol(s)");
assert(o.fn.name, "fn");
assert({ [symbol]: () => 1 }[symbol].name, "[s]");
