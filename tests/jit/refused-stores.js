// What an object refuses, where compiled code stores by itself: sealed, frozen and closed arrays, proxies, holes, joined keys.
const print = globalThis.print ?? console.log;
function app(a, v) { "use strict"; try { a[a.length] = v; return "ok" + a.length; } catch (e) { return e.name + a.length; } }
// not strict, also when the file is run as a module
const loose = new Function("a", "i", "v", "a[i] = v; return a.length + ':' + (i in a);"), sloppy = new Function("o", "v", "o.x = v; return o.x;");
function push(a, v) { try { return a.push(v); } catch (e) { return e.name + a.length; } }
function put(o, v) { "use strict"; try { o.x = v; return "ok"; } catch (e) { return e.name; } }
function names(o) { let s = ""; for (const k in o) s += k + ","; return s; }
function parts(it) { const o = {}; [o.a, o.b, o.c] = it; return String(o.a) + o.b + o.c; }
function key(m, a, b) { return m.get(a + b); }
const mk = [() => [1, 2], () => Object.seal([1, 2]), () => Object.freeze([1, 2]), () => Object.preventExtensions([1, 2]), () => { const a = [1, 2, 3]; Object.defineProperty(a, "length", { writable: false }); return a; }];
const refuse = new Proxy({}, { defineProperty: () => false }), no = new Proxy({}, { set: () => false }), yes = new Proxy({ x: 1 }, {});
const long = "abcdefghij".repeat(30), map = new Map([[long + "1", 1], [long + "2", 2], ["ab", 3]]);
let steps = 0; const it = n => ({ [Symbol.iterator]() { let i = 0; return { next() { steps++; return { done: i >= n, value: i++ }; }, return() { return {}; } }; } });
for (let r = 0; r < 4000; r++) {
  const k = r < 2000 ? 0 : r % mk.length;
  const v = [app(mk[k](), r), loose(mk[k](), 2, 5), loose(mk[k](), 5, 5), push(mk[k](), r), put(r < 2500 ? {} : [refuse, no, yes][r % 3], r), sloppy(r < 2500 ? {} : [refuse, no, yes][r % 3], 7),
             names(r % 2 ? [1, , 3] : [1, 2]), parts(it(r % 4)), key(map, long, 1 + r % 2), key(map, "a", "b"), steps];
  if (r % 499 === 0 || (r > 3990)) print(r, v.join(" "));
}
