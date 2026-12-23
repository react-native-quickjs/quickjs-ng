import { assert } from "./assert.js";

// `test` reads `exec` after its argument is a string, and uses the builtin match only while `exec` is the builtin one.
const own = /a/;
assert(own.test({ toString() { own.exec = () => ({}); return "b"; } }), true);
const none = /a/;
assert(none.test({ toString() { none.exec = () => null; return "a"; } }), false);
const exec = RegExp.prototype.exec;
assert(/a/.test({ toString() { RegExp.prototype.exec = () => ({}); return "b"; } }), true);
assert(/a/.test("b"), true);
RegExp.prototype.exec = exec;
assert(/a/.test("b"), false);
let order = "";
try { RegExp.prototype.test.call(1, { toString() { order += "text "; return ""; } }); } catch (e) { order += e.name; }
assert(order, "TypeError");

// the other properties of the prototype do not matter to it
const flags = Object.getOwnPropertyDescriptor(RegExp.prototype, "flags");
Object.defineProperty(RegExp.prototype, "flags", { get() { throw new Error("read"); }, configurable: true });
assert(/a/.test("xa"), true);
const sticky = /a/y;
assert([sticky.test("ab"), sticky.lastIndex, sticky.test("ab"), sticky.lastIndex].join(), "true,1,false,0");
Object.defineProperty(RegExp.prototype, "flags", flags);
const global = /a/g;
assert([global.test("xa"), global.lastIndex, global.test("xa"), global.lastIndex].join(), "true,2,false,0");
Object.defineProperty(RegExp.prototype, "exec", { get() { return () => ({}); }, configurable: true });
assert(/a/.test("b"), true);
Object.defineProperty(RegExp.prototype, "exec", { value: exec, writable: true, configurable: true });
delete RegExp.prototype.exec;
let thrown = "";
try { thrown = String(/a/.test("a")); } catch (e) { thrown = e.name; }
RegExp.prototype.exec = exec;
assert(thrown, "true");
assert(/a/.test("a"), true);
