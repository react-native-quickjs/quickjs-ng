import { assert, assertThrows } from "./assert.js";
import * as std from "qjs:std";

// `undefined` is a property of the global object that no declaration of a script can hide, but an eval has a scope of its own.
assert((0, eval)("let undefined = 1; undefined"), 1);
assert((0, eval)("const undefined = 2; (() => undefined)()"), 2);
assert((0, eval)("'use strict'; let undefined = 3; undefined"), 3);
assert(eval("let undefined = 4; undefined"), 4);
assert((0, eval)("let undefined; undefined"), void 0);
assert((0, eval)("typeof undefined"), "undefined");
assertThrows(SyntaxError, () => std.evalScript("let undefined"));
assertThrows(SyntaxError, () => std.evalScript("const undefined = 1"));
