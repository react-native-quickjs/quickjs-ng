/* A base constructor run for many kinds of object: every store in it adds a field to as many shapes. In between, prototypes get setters and
   read-only fields of the same names, objects stop being extensible, and fields are deleted. */
function Base(n) { this.kind = n; this.type = null; this.flags = 8; this.pos = n + 0.5; this.note = "n" + n; }
Base.prototype.sum = function () { return this.kind + this.flags + this.pos + this.note.length; };
const kinds = [];
for (let i = 0; i < 40; i++) {
    const K = function (n) { Base.call(this, n); this["own" + i % 5] = i; };
    K.prototype = Object.create(Base.prototype); K.prototype.constructor = K; kinds.push(K);
}
let h = 0, sets = 0, thrown = 0;
function round(n) { for (let i = 0; i < n; i++) { try { const o = new kinds[i % 40](i & 15); h = (h * 31 + o.sum() + Object.keys(o).length) | 0; } catch (e) { thrown++; } } }
round(12000); print(h);
Object.defineProperty(kinds[3].prototype, "flags", { set(v) { sets++; this.hidden = v; }, get() { return 100; }, configurable: true });
round(4000); print(h, sets, Object.keys(new kinds[3](1)).join());
Object.defineProperty(kinds[7].prototype, "type", { value: 9, writable: false, configurable: true });
round(4000); print(h, sets, thrown);
delete kinds[3].prototype.flags; delete kinds[7].prototype.type;
round(4000); print(h, sets, Object.keys(new kinds[3](1)).join(), Object.keys(new kinds[7](1)).join());
function fill(o, v) { "use strict"; o.kind = v; o.note = v; return o; }
let refused = 0;
for (let i = 0; i < 6000; i++) {
    const o = Object.create(kinds[i % 40].prototype);
    if (i % 5 === 1) Object.preventExtensions(o);
    try { fill(o, i); if (i % 3 === 0) { delete o.kind; fill(o, i + 1); } h = (h * 7 + o.kind + Object.keys(o).join().length) | 0; } catch (e) { refused++; }
}
print(h, refused);
