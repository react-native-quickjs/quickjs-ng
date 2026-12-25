// in sloppy code the elements of `arguments` are the parameters: a store to one changes the other. A module is strict, so these are made from text.
const src = {
  mapped: ["a", "b", "var t = 1; a = 10; t += arguments[0]; arguments[1] = 20; return t + b + arguments.length;"],
  put: ["a", "b", "arguments[1] = 20; return b;"],
  incr: ["a", "b", "arguments[1]++; arguments[0] += 5; return a * 100 + b;"],
  back: ["a", "b", "b = 7; return arguments[1];"],
  loop: ["a", "b", "for (var i = 0; i < arguments.length; i++) arguments[i] = i + 40; return a * 100 + b;"],
  inloop: ["a", "b", "var s = 0; for (var i = 0; i < 50; i++) { arguments[0] = i; s += a; a += 1; s += arguments[0]; } return s;"],
  local: ["a", "b", "var x = arguments; x[1] = 20; return b;"],
  given: ["a", "b", "set(arguments); return a + b;"],
  closed: ["a", "b", "var f = function () { a = a + 1; return arguments.length; }; f(); arguments[0] += 10; return a + '|' + arguments[0];"],
  cut: ["a", "b", "delete arguments[0]; arguments[0] = 9; return a;"],
  strict: ["a", "b", "'use strict'; arguments[1] = 20; return b;"],
  few: ["a", "b", "c", "arguments[2] = 5; c = c === undefined ? 1 : 2; return c + '|' + arguments[2] + '|' + arguments.length;"],
};
globalThis.set = (x) => { x[0] = 100; x[1] = 200; };
for (const k in src) { const f = new Function(...src[k]); let r; for (let i = 0; i < 4000; i++) r = f(1, 2); print(k, r, f(3, 4), f(1), f(1, 2, 3)); }
