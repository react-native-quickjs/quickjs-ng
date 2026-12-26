// A closure assigns to a parameter: `arguments` of a sloppy function has the new value, that of a strict one the old one.
function a(x) { (function () { x = 1; })(); return arguments[0]; }
function b(x) { (function () { x = 1; })(); return arguments.length + arguments[0]; }
function c(x) { const r = arguments[0]; (function () { x = 1; })(); return r * 10 + arguments[0]; }
function d(x) { const f = () => x++; f(); return Math.max.apply(null, arguments); }
function e(x, y) { "use strict"; (function () { x = 1; })(); return arguments[0] + arguments[1] + x; }
function f(x, y) { const g = () => { y = x + 1; }; g(); arguments[0] = 5; g(); return arguments[1] * 100 + y; }
function g(x) { const h = () => { x = 9; }; h(); return arguments.length > 1 ? arguments[1] : arguments[0]; }
const s = [0, 0, 0, 0, 0, 0, 0];
for (let k = 0; k < 20000; k++) {
    s[0] += a(42); s[1] += b(42, 0); s[2] += c(42); s[3] += d(3, 1); s[4] += e(7, 8); s[5] += f(1, 2); s[6] += g(1) + g(1, 2);
}
console.log(s.join());
