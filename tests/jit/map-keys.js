// A key of each kind is found again by any value that is the same, and by nothing else.
const log = typeof print === "function" ? print : console.log;
const objects = Array.from({ length: 300 }, (_, i) => (i % 3 === 0 ? { i } : i % 3 === 1 ? [i] : () => i));
const symbols = [Symbol("a"), Symbol("a"), Symbol.for("a"), Symbol.iterator];
const numbers = [0, 1, -1, 1.5, 2 ** 31, -(2 ** 31), 2 ** 53, NaN, Infinity, 1n, 2n ** 70n, 5n];
const strings = ["", "a", "length", "item1", "item2", "\u20ac uro", "x".repeat(40)];
const others = [true, false, null, undefined];
function has(s, a) { let n = 0; for (let i = 0; i < a.length; i++) if (s.has(a[i])) n++; return n; }
function sum(m, a) { let n = 0; for (let i = 0; i < a.length; i++) n += m.get(a[i]) ?? 1000; return n; }
const all = [...objects, ...symbols, ...numbers, ...strings, ...others];
const s = new Set(all), m = new Map(all.map((k, i) => [k, i])), w = new WeakMap(objects.map((k, i) => [k, i]));
const again = [-0, 0 / 0, 1.0, 3 / 2, BigInt(1), 2n ** 69n * 2n, ...strings.map(t => t.split("").join("")), ...strings.map(t => t.slice(0, 1) + t.slice(1))];
const none = [{}, [], () => 0, Symbol("a"), "b", "item3", 2, 0.5, 3n, "0", "true"];
let t = 0;
for (let k = 0; k < 300; k++)
    t += has(s, all) + has(s, again) * 7 + has(s, none) * 1e6 + sum(m, all) + sum(m, again) + sum(m, none) + sum(w, objects) + sum(w, none);
log(s.size, m.size, has(s, all), has(s, again), has(s, none), sum(m, none), sum(w, none), t);
for (let i = 0; i < 300; i += 2) { s.delete(objects[i]); m.delete(objects[i]); w.delete(objects[i]); }
log(has(s, objects), has(w, objects), sum(m, objects), m.get(strings.at(-1).slice()), m.get("ite" + "m2"));
let rope = "x"; for (let i = 0; i < 39; i++) rope += "x";
log(m.get(rope) === m.get("x".repeat(40)), s.has(rope));
