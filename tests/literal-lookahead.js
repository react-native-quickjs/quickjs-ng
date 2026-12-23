/* What a parser finds out by reading ahead over a literal or a parenthesis (is it an assignment pattern, the parameters of an arrow function) does not
   depend on how far it reads, on what an enclosing scan has found, or on what was compiled before. */
import { assert } from "./assert.js";

const run = (src) => (0, eval)(src);
const fails = (src) => { try { run(src); } catch (e) { return `${e.name}: ${e.message} ${e.stack.match(/:(\d+:\d+)/)?.[1]}`; } return "compiles"; };

// patterns that look like something else at first
globalThis.f = () => f; globalThis.g = [5]; globalThis.a = globalThis.b = globalThis.c = 0;
run("[f().x] = [1]"); assert(f.x, 1);
run("[f()[g]] = [2]"); assert(f[5], 2);
run("var F; [(F = function () {}).x] = [3]"); assert(F.x, 3);
run("[function () {}.x, class {}.y, 'z'.w, /[}\\]]/.v, (a), `t`.u] = [1, 1, 1, 1, 4]"); assert(a, 4);
run("({ if: a, 'k': [b], 1: g[0], ['c' + 1]: c, ...f.rest } = { if: 1, k: [2], 1: 3, c1: 4, more: 5 })");
assert([a, b, g[0], c, f.rest.more].join(), "1,2,3,4,5");
run("[a = [{ x: [1, 2] }], [b] = [7], { c } = { c: function () { return [1]; } }] = []"); assert(a[0].x[1] + b + c()[0], 10);
run("[[[[a]]], [[{ b: [c] }]]] = [[[[1]]], [[{ b: [2] }]]]"); assert(a + c, 3);
assert(run("[{ a: 1 }.a] == 1 && [[1, 2], [3]][0][1]"), 2);

// arrow functions
assert(run("((a, [b, c] = [2, 3], { d = 4, e: { g } = { g: 5 } } = {}, ...r) => a + b + c + d + g + r.length)(1, undefined, undefined, 0, 0)"), 17);
assert(run("(a, b), (a) + 1, (g[0]), ((a, b) => b)(1, 6)"), 6);
assert(run("(b = (c = (a) => a, 1), b)"), 1);

// a regexp that an enclosing function takes for a division, or the other way round
assert(run("({ async f(s) { return { x: await /}=/.exec(s) }; } }).f.length"), 1);
assert(run("[function (a) { if (a) /[{']/.test(a); let x; [x] = [9]; return x; }][0](1)"), 9);
assert(run("[function* () { const o = { y: yield /}=/ }; return o.y; }][0]().next().value.source"), "}=");

// errors are those of the pattern or of the literal, where they are
assert(fails("x = 1;\n({ a: 1 } = {})"), "SyntaxError: invalid destructuring target 2:9");
assert(fails("({ a: 1, b: ! } = {})"), "SyntaxError: invalid destructuring target 1:8");
assert(fails("({ a: 1, b: ! })"), "SyntaxError: unexpected token in expression: '}' 1:15");
assert(fails("(a, 1) => 2"), "SyntaxError: missing formal parameter 1:5");
let calls = 0;
Error.prepareStackTrace = () => { calls++; return ""; };
fails("({ a: 1 } = {})");
Error.prepareStackTrace = undefined;
assert(calls, 1);

// deep nesting, and a long literal whose last element tells
const n = 200;
assert(JSON.stringify(run("[".repeat(n) + "1" + "]".repeat(n))).length, 2 * n + 1);
run("[" + "a, ".repeat(5000) + "f.last] = Array.from({ length: 5001 }, (_, i) => i)"); assert(f.last, 5000);
assert(run("[" + "a, ".repeat(5000) + "f.last]").length, 5001);

