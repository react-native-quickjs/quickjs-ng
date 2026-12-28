// A global that is an accessor of the global object: its getter is built into compiled code. Every change of it is seen at the next read.
import { assert } from "./assert.js";

const G = globalThis, define = (name, get, set) => Object.defineProperty(G, name, { get, set, enumerable: false, configurable: true });
const thrown = (f) => { try { f(); } catch (e) { return e; } };

// what it returns, `this`, and one that counts
let thing = { a: 1 }, reads = 0;
define("gThing", function () { return thing; }, (v) => { thing = v; });
define("gThis", function () { "use strict"; return this; });
define("gCount", () => ++reads);
const sum = (n) => { let s = 0; for (let i = 0; i < n; i++) s += gThing.a; return s; };
const who = (n) => { let s = 0; for (let i = 0; i < n; i++) s += gThis === G ? 1 : 0; return s; };
const count = (n) => { let last; for (let i = 0; i < n; i++) last = gCount; return last; };
for (let r = 0; r < 30; r++) {
    assert(sum(200), 200);
    assert(who(200), 200);
    assert(count(100), (r + 1) * 100);
}

// the value behind it, through the setter; then another getter, only another setter, a value, and nothing at all
gThing = { a: 2 };
assert(sum(200), 400);
define("gThing", () => ({ a: 3 }), undefined);
assert(sum(200), 600);
define("gThing", G.__lookupGetter__("gThing"), () => {});
for (let r = 0; r < 20; r++) assert(sum(200), 600);
Object.defineProperty(G, "gThing", { value: { a: 4 }, writable: true, configurable: true });
for (let r = 0; r < 20; r++) assert(sum(200), 800);
delete G.gThing;
assert(thrown(() => sum(1)) instanceof ReferenceError, true);
assert(((n) => typeof gThing)(1), "undefined");
define("gThing", () => ({ a: 5 }));
for (let r = 0; r < 20; r++) assert(sum(200), 1000);
define("gThing", undefined, () => {});
assert(thrown(() => sum(1)) instanceof TypeError, true);

// changed in the middle of the loop, by the getter itself
let turn = 0;
const second = () => 2;
define("gSelf", () => { if (++turn === 5000) define("gSelf", second); return 1; });
const self = (n) => { let s = 0; for (let i = 0; i < n; i++) s += gSelf; return s; };
assert(self(8000), 5000 + 2 * 3000);

// one that throws, caught in the function that reads it, with the variables of that moment
let limit = 1e9, at = 0;
define("gThrows", () => { if (++at > limit) throw new RangeError("at " + at); return at; });
const caught = (n) => { let i = 0, s = 0; try { for (; i < n; i++) s += gThrows; } catch (e) { return i + ":" + s + ":" + e.message; } return s; };
for (let r = 0; r < 30; r++) { at = 0; assert(caught(100), 5050); }
at = 0; limit = 50;
assert(caught(100), "50:1275:at 51");

// a function called through it, natives, and what the getter is asked for besides a read
define("gFn", () => (x) => x + 1);
define("gNative", Object.getOwnPropertyDescriptor(Object.prototype, "__proto__").get);
const call = (n) => { let s = 0; for (let i = 0; i < n; i++) s += gFn(i); return s; };
const proto = (n) => { let s = 0; for (let i = 0; i < n; i++) s += gNative === Object.getPrototypeOf(G) ? 1 : 0; return s; };
const kind = (n) => { let s = ""; for (let i = 0; i < n; i++) s = typeof gFn + typeof gNowhere; return s; };
for (let r = 0; r < 30; r++) {
    assert(call(100), 5050);
    assert(proto(100), 100);
    assert(kind(100), "functionundefined");
}
