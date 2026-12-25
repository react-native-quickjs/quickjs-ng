// Stores over holes, at the end and past it, by code that has seen all of them; and what a store must not do then.
function put(a, i, v) { a[i] = v; return a; }
function down(n) { var a = [], i = n; while (--i >= 0) a[i] = i * 2; return a; }
function fill(a, n) { for (var i = 0; i < n; i++) a[i] = { i }; return a; }
let sum = 0;
for (let r = 0; r < 3000; r++) {
    const a = down(r % 40);
    if (a.length !== r % 40) throw new Error("length " + a.length);
    for (let i = 0; i < a.length; i++) if (a[i] !== i * 2) throw new Error("value at " + i);
    const h = new Array(8);
    put(h, 3, "x"); put(h, 8, 1); put(h, 12, r);
    if (h.length !== 13 || 10 in h || !(12 in h) || 2 in h || h[3] !== "x") throw new Error("holes");
    const o = fill([], r % 9);
    fill(o, 9);
    sum += o.length + o[8].i;
}
if (sum !== 3000 * 17) throw new Error("sum " + sum);
const caught = f => { try { f(); return "none"; } catch (e) { return e.name; } };
"use strict";
function sput(a, i, v) { "use strict"; a[i] = v; }
for (let r = 0; r < 3000; r++) { const a = [1, , 3]; sput(a, 1, r); sput(a, 3, r); sput(a, 6, r); if (a.length !== 7 || a[1] !== r) throw new Error("sput"); }
const frozen = Object.freeze([1, , 3]), closed = Object.preventExtensions([1, , 3]), fixed = Object.defineProperty([1, 2], "length", { writable: false });
if (caught(() => sput(frozen, 0, 5)) !== "TypeError" || caught(() => sput(closed, 1, 5)) !== "TypeError" || caught(() => sput(closed, 3, 5)) !== "TypeError" ||
    caught(() => sput(fixed, 2, 5)) !== "TypeError" || caught(() => sput(fixed, 9, 5)) !== "TypeError") throw new Error("must throw");
if (1 in closed || closed.length !== 3 || fixed.length !== 2 || frozen[0] !== 1) throw new Error("must not change");
const far = []; sput(far, 4000000000, 1); sput(far, 100000000, 2);
if (far.length !== 4000000001 || far[100000000] !== 2 || Object.keys(far).length !== 2) throw new Error("far");
class My extends Array {} const my = new My(); sput(my, 2, 7); if (my.length !== 3 || 0 in my) throw new Error("subclass");
let seen = 0;
Object.defineProperty(Array.prototype, 5, { set(v) { seen = v; }, get() { return "p"; }, configurable: true });
const late = [1, 2]; sput(late, 5, 42); sput(late, 2, 1);
if (seen !== 42 || late.length !== 3 || late[5] !== "p") throw new Error("setter " + seen + " " + late.length);
delete Array.prototype[5];
console.log("ok");
