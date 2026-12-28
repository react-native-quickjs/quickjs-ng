import { assert, assertThrows } from "./assert.js";

// Bound functions without bound arguments pass on the caller's arguments; one of Function.prototype.call takes `this` from them.

const { bind, call, apply } = Function.prototype;
const uncurry = bind.bind(call);
const loop = (f, n = 3000) => { let r; for (let i = 0; i < n; i++) r = f(i); return r; };

// native targets, with fewer and more arguments than they have parameters
const slice = uncurry(String.prototype.slice), charCodeAt = uncurry(String.prototype.charCodeAt);
const push = uncurry(Array.prototype.push), get = uncurry(Map.prototype.get), max = bind.bind(apply)(Math.max);
const list = [], map = new Map([[1, "one"]]);
assert(loop(() => slice("hello", 1, 3)), "el");
assert(loop(() => slice("hello", 1)), "ello");
assert(loop(() => slice("hello")), "hello");
assert(loop(() => slice("hello", 1, 3, 9, 9)), "el");
assert(loop((i) => charCodeAt("abc", i % 3)), 99);
assert(loop((i) => push(list, i, i)), 6000);
assert(loop(() => get(map, 1)), "one");
assert(loop((i) => max(null, [i, 1])), 2999);
assert(loop(() => Math.max.bind(null)(1, 3, 2)), 3);
assert(String.prototype.slice.call.call(String.prototype.slice, "hello", 1), "ello");

// functions of the program: `this`, the number of arguments, and arguments that the callee changes
const sloppy = new Function("a", "b", "a = 7; return [this, arguments.length, a, b];");
function strict(a, b) { a = 7; return [this, arguments.length, a, b]; }
const usloppy = uncurry(sloppy), ustrict = uncurry(strict), self = { x: 1 };
for (let i = 0; i < 3000; i++) {
    let arg = 1;
    let r = ustrict(self, arg);
    if (r[0] !== self || r[1] !== 1 || r[2] !== 7 || r[3] !== undefined || arg !== 1) throw new Error("ustrict " + i);
    r = ustrict();
    if (r[0] !== undefined || r[1] !== 0) throw new Error("no arguments " + i);
    r = usloppy(null, 1, 2);
    if (r[0] !== globalThis || r[1] !== 2 || r[3] !== 2) throw new Error("usloppy " + i);
    r = strict.bind(self)(arg, 5, 6);
    if (r[0] !== self || r[1] !== 3 || r[3] !== 5) throw new Error("bind " + i);
}

// what is not a function, or is called without `new`
const nothing = call.bind({});
assertThrows(TypeError, () => loop(() => nothing(1)));
assertThrows(TypeError, () => loop(() => uncurry(class {})({})));
assertThrows(TypeError, () => loop(() => uncurry(Map)({})));
assertThrows(TypeError, () => loop(() => new (uncurry(sloppy))()));

// `new`, proxies, generators and async functions as targets; bound functions of bound functions
class A { constructor(v) { this.v = v; this.t = new.target; } }
const B = A.bind(null);
assert(loop((i) => new B(i).v), 2999);
assert(new B(1).t, A);
assert(Reflect.construct(B, [1], Array).t, Array);
const seen = [];
const proxy = new Proxy(sloppy, { apply(t, th, args) { seen.length = 0; seen.push(th, ...args); return "proxy"; } });
assert(loop(() => uncurry(proxy)(self, 1, 2)), "proxy");
assert(seen[0], self);
assert(seen.length, 3);
assert(loop(() => [...uncurry(function* (n) { yield this.x; yield n; })(self, 5)].join()), "1,5");
assert(loop(() => uncurry(strict.bind(self))("other", 3)[0]), self);
assert(loop(() => uncurry(uncurry(strict))(null, self, 3)[0]), self);
let deep = strict;
for (let i = 0; i < 50; i++) deep = deep.bind(self);
assert(loop(() => deep(3)[0]), self);

// a function that drops the only reference to the bound function while it runs
let held = uncurry(function (n) { held = null; const junk = []; for (let i = 0; i < 50; i++) junk.push({ i }); return this.x + n + junk.length; });
for (let i = 0; i < 2000; i++) {
    const f = held;
    if (held(self, 1) !== 52) throw new Error("held " + i);
    held = uncurry(function (n) { held = null; const junk = []; for (let k = 0; k < 50; k++) junk.push({ k }); return this.x + n + junk.length; });
}

// recursion ends with an error, and the arguments have a limit
const again = uncurry(function f(n) { return again(this, n + 1); });
assertThrows(RangeError, () => again(self, 0));
let chain = strict;
for (let i = 0; i < 2000; i++) chain = chain.bind(self);
assert(chain(1)[0], self);

// chains that are longer than the stack; without names, which would grow
const plain = (f) => Object.defineProperty(f, "name", { value: "" });
const LINKS = 200000;
const either = (f, value) => { try { assert(f(), value); } catch (e) { if (!(e instanceof RangeError)) throw e; } };
let long = plain(function (a) { return a; });
for (let i = 0; i < LINKS; i++) long = plain(long.bind(null));
either(() => long(1), 1);
either(() => [1, 2].map(long).join(), "1,2");
either(() => loop(() => long(1), 150), 1);        // each goes over all links
long = plain(function () { return 5; });
for (let i = 0; i < LINKS; i++) long = plain(Function.prototype.call.bind(long));
either(() => long(1), 5);
either(() => [1].map(long).join(), "5");
long = plain(function () { return arguments.length; });
for (let i = 0; i < LINKS; i++) long = plain(i % 2 ? long.bind(null) : long.bind(null, i));
either(() => long(1), LINKS / 2 + 1);
either(() => [1].map(long).length, 1);
assertThrows(RangeError, () => slice(...new Array(200000).fill("a")));

// the stack of an error: the builtin and the caller, and nothing for Function.prototype.call
const each = uncurry(Array.prototype.forEach);
function thrower() { throw new Error("x"); }
function caller() { each([1], thrower); }
for (let i = 0; i < 3000; i++) {
    let stack = "";
    try { caller(); } catch (e) { stack = e.stack; }
    const names = stack.split("\n").map((l) => (/^ *at (\S+)/.exec(l) || [0, ""])[1]).filter((n) => n);
    if (names[0] !== "thrower" || !/forEach$/.test(names[1]) || names[2] !== "caller") throw new Error(i + ": " + stack);
}
