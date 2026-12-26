// Reads by name of objects of many shapes: own values, inherited ones, what is not there, getters, arrays, proxies, and changes on the way.
class P { get g() { return this.k * 2; } m() { return 7; } }
P.prototype.up = "up";
const objs = [];
for (let i = 0; i < 40; i++) {
    const o = i % 3 ? new P() : {};
    for (let j = 0; j < i % 13; j++) o["f" + i + "_" + j] = j;
    o.k = i;
    if (i % 5 == 0) o.up = i;
    objs.push(o);
}
objs.push([1, 2, 3], new Proxy({ k: 5, up: "in" }, { get(t, n) { return n === "k" ? 1000 : t[n]; } }), Object.assign(() => 1, { k: 3 }), new Map(), new Uint8Array(4));
function read(o) { return o.k; }
function up(o) { return o.up; }
function len(o) { return o.length; }
function sum() {
    let s = 0, u = "", l = 0;
    for (const o of objs) { const k = read(o); s += k === undefined ? 1 : k; u += typeof up(o); l += len(o) === undefined ? 1 : len(o); }
    return s + " " + u.length + " " + l;
}
let last;
for (let i = 0; i < 3000; i++) { const s = sum(); if (s !== last) print(i, last = s); }
P.prototype.up = 5;
print(sum());
delete P.prototype.up;
print(sum());
Object.prototype.up = "all";
print(sum());
delete Object.prototype.up;
Object.defineProperty(objs[7], "k", { get() { return 500; }, configurable: true });
for (let i = 0; i < 3000; i++) { const s = sum(); if (s !== last) print(i, last = s); }
objs[7] = objs[8];
for (const o of objs) if (!Array.isArray(o)) try { o.k = 0.5; } catch (e) { print(e.name); }
print(sum());
