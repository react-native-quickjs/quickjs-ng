// `[]` and arrays made with a length: kept, dropped, grown past the room they start with, and Array[Symbol.species] changed while map runs in a loop
var p = typeof print === "function" ? print : console.log, out = [], keep = [], i, k;
function push(n) { var a = []; for (var i = 0; i < n; i++) a.push(i & 1 ? { i } : "v" + i); return a; }
function index(n) { var a = []; for (var i = 0; i < n; i++) a[i] = [i]; return a; }
function two() { var a = [], b = []; a.push(b); b.push(a); return a; }
function late(n) { var a = []; a.x = n; for (var i = 0; i < n; i++) a.unshift(i); a.length = n >> 1; a.push("end"); return a; }
function room(n, m) { var a = new Array(n); for (var i = 0; i < m; i++) a[i] = { i }; return a; }
function nest() { return { a: [], b: [[], []], c: [1, []] }; }
var str = (a) => JSON.stringify(a, (k, v) => v === a ? "self" : v);
for (i = 0; i < 6000; i++) {
    var n = i % 13, a = push(n), b = index(n), c = late(n), d = room(9 + i % 60, i % 9 ? n : 9 + i % 60), e = nest(), f = two();
    e.b[0].push(a); e.a.push(1, 2, 3, 4, 5); if (i % 7 === 0) keep.push(a, b, c, d, e, f); if (keep.length > 900) keep.splice(0, 700);
    if (i % 1499 === 0) { typeof gc === "function" && gc(); out.push(str(a), str(b), str(c), c.x, str(d).slice(0, 60), d.length, JSON.stringify(e), f[0][0] === f); }
}
for (k = 0, i = 0; i < keep.length; i++) k += JSON.stringify(Array.isArray(keep[i]) && Array.isArray(keep[i][0]) && keep[i][0][0] === keep[i] ? "loop" : keep[i]).length;
out.push(k);
class Mine extends Array {}
var src = [1, 2, 3], twice = (a) => a.map((x) => x * 2), odd = (a) => a.filter((x) => x & 1), names = () => [twice(src).constructor.name, odd(src).constructor.name, String(twice(src)), String(src.concat([4])), src.slice(1).constructor.name];
for (i = 0; i < 3000; i++) names();
out.push(names().join());
var old = Object.getOwnPropertyDescriptor(Array, Symbol.species);
Object.defineProperty(Array, Symbol.species, { get() { return Mine; }, configurable: true }); out.push(names().join());
Object.defineProperty(Array, Symbol.species, old); out.push(names().join());
Array.prototype.constructor = { [Symbol.species]: Mine }; out.push(names().join());
Array.prototype.constructor = Array; out.push(names().join());
src.constructor = Mine; out.push(names().join()); delete src.constructor; out.push(names().join());
Object.defineProperty(Array, Symbol.species, { value: undefined, configurable: true }); out.push(names().join()); Object.defineProperty(Array, Symbol.species, old);
Object.setPrototypeOf(src, Mine.prototype); out.push(names().join()); Object.setPrototypeOf(src, Array.prototype); out.push(names().join());
p(out.join("\n"));
