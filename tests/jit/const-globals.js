// Globals whose values are built into the code, and what happens when one of them is written after all, in every way there is.
// The program is evaluated as a script of its own, for a test file may be a module, whose names are not global.
(0, eval)(String(function () {
var LIMIT = 7, NAME = "abc", RATE = 1.5, ON = true, TABLE = [1, 2, 3], LATE = 3;
let step = 2;
const FIXED = 11;
function add(a, b) { return a + b; }
function Kind(n) { this.n = n; }
function read(i) { return add(i % LIMIT, FIXED) + step + NAME.length + (ON ? 1 : 0) + TABLE[i % 3] * RATE + new Kind(i).n % 5; }
function other(i) { return LIMIT * i + (ON ? add(i, 1) : 0); }
function third(i) { return NAME + LIMIT + (i & 1); }
function sum(n) { var s = 0; for (var i = 0; i < n; i++) { s += read(i); s += other(i) % 13; s += third(i).length; } return s; }
function show(what) { console.log(what, sum(3000), sum(3000)); }
show("start"); show("again"); show("and again");
LIMIT = 9; show("plain write");
globalThis.LIMIT = 5; show("through the object");
Object.defineProperty(globalThis, "NAME", { value: "abcdef" }); show("defined");
step = 40; show("a let");
Reflect.set(globalThis, "RATE", 3); show("Reflect.set");
(0, eval)("ON = false"); show("eval");
add = function (a, b) { return a - b; }; show("a function");
(0, eval)("function Kind(n) { this.n = n + 1; }"); show("declared again");
Object.assign(globalThis, { TABLE: [4, 5, 6] }); show("Object.assign");
// written in the middle of a loop, by a callee, by the loop itself, and by a getter
var flip = 100;
function late(i) { if (i == 2500) flip = -1; return i & 1; }
function middle(n) { var s = 0; for (var i = 0; i < n; i++) { s += flip; s += late(i); s += flip; } return s; }
console.log(middle(3000), middle(3000), flip);
var own = 5;
function self(n, at) { var s = 0; for (var i = 0; i < n; i++) { s += own; if (i == at) own = i; s += own; } return s; }
for (var k = 0; k < 12; k++) self(400, -1);
console.log(self(3000, 2000), self(3000, 10), own);
var got = 1, box = { get v() { if (got < 50000 && got++ == 2222) LATE = "x"; return 1; } };
function getter(n) { var s = ""; for (var i = 0; i < n; i++) { box.v; if (i % 500 == 0) s += LATE; } return s; }
console.log(getter(2000), getter(2000), getter(2000));
// becomes an accessor, and goes away
Object.defineProperty(globalThis, "Kind2", { value: function () { return 1; }, configurable: true, writable: true });
function calls(n) { var s = 0; for (var i = 0; i < n; i++) s += Kind2(); return s; }
console.log(calls(4000), calls(4000));
var ngot = 0;
Object.defineProperty(globalThis, "Kind2", { get: function () { ngot++; return function () { return 2; }; }, configurable: true });
console.log(calls(100), ngot);
delete globalThis.Kind2;
try { calls(10); console.log("no"); } catch (e) { console.log(e.name, e.message); }
// a new let of the same name hides the property
function hid(n) { var s = 0; for (var i = 0; i < n; i++) s += parts(); return s; }
globalThis.parts = function () { return 1; };
console.log(hid(4000), hid(4000));
if (typeof std !== "undefined" && std.evalScript) std.evalScript("let parts = function () { return 3; }"); else (0, eval)("var parts = function () { return 3; }");
console.log(hid(4000));
// a counter that is quiet for a while
var quiet = 0;
function peek(n) { var s = 0; for (var i = 0; i < n; i++) s += quiet; return s; }
var out = [];
for (k = 0; k < 40; k++) { if (k > 20) quiet++; out.push(peek(1500)); }
console.log(out.join());
}).replace(/^function \(\) \{|\}$/g, ""));
