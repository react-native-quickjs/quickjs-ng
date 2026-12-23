import { assert } from "./assert.js";

// A backtrace does not list Function.prototype.call, whichever way the function it forwards to is entered.

const names = (stack) => stack.split("\n").map((l) => (/^ *at (\S+)/.exec(l) || [0, ""])[1]).filter((n) => n);
const between = (list) => list.slice(0, list.indexOf("caller")).join(" < ");

function plain() { return new Error("x").stack; }
function withArguments() { arguments[0] = 1; return new Error("x").stack; }
function withDefault(a = () => a) { return new Error("x").stack; }
function* gen() { yield new Error("x").stack; }
class C { #p = 1; m() { return this.#p && new Error("x").stack; } }

function caller(f) { return f(); }

for (let i = 0; i < 50; i++) {
    assert(between(names(caller(() => plain.call(null) + ""))), "plain < <anonymous>");
    assert(between(names(caller(() => withArguments.call(null, 2) + ""))), "withArguments < <anonymous>");
    assert(between(names(caller(() => withDefault.call(null) + ""))), "withDefault < <anonymous>");
    assert(between(names(caller(() => C.prototype.m.call(new C()) + ""))), "m < <anonymous>");
    assert(between(names(caller(() => plain.call.call(plain, null) + ""))), "plain < <anonymous>");
    assert(between(names(caller(() => gen.call(null).next().value + ""))), "gen < next < <anonymous>");
}

// the error of a call that cannot be made
let e;
try { caller(() => Function.prototype.call.call(1)); } catch (x) { e = x; }
assert(e instanceof TypeError);
assert(names(e.stack).includes("call"), false);

// the limit counts the frames that are listed
const limit = Error.stackTraceLimit;
Error.stackTraceLimit = 3;
const three = names(caller(() => withArguments.call(null, 2) + ""));
Error.stackTraceLimit = limit;
assert(three.join(" < "), "withArguments < <anonymous> < caller");

// a function that prepares the stack sees the same frames
Error.prepareStackTrace = (_, sites) => sites.map((s) => s.getFunctionName());
const sites = caller(() => withArguments.call(null, 2));
Error.prepareStackTrace = undefined;
assert(sites.includes("call"), false);
assert(sites[0], "withArguments");
