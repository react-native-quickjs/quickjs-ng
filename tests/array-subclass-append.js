// Elements added to the end of an array of a subclass: a prototype on the way that has the index decides, whenever it got it.
class M extends Array {}
class N extends M {}
// sloppy, however the file is run: a store that a prototype forbids does nothing
const fill = new Function("C", "n", "const a = new C(); for (let i = 0; i < n; i++) a[i] = i; return a;");
let s = 0;
for (let i = 0; i < 300; i++) s += fill(N, 20).length + fill(M, 20)[19];
print(s);
const seen = [];
Object.defineProperty(M.prototype, 5, { set(v) { seen.push(v); }, get() { return "p"; }, configurable: true });
for (let i = 0; i < 3; i++) { const a = fill(N, 8); print(a.length, a[5], a.hasOwnProperty(5), a.hasOwnProperty(6)); }
print(seen.join());
delete M.prototype[5];
for (let i = 0; i < 3; i++) { const a = fill(N, 8); print(a.length, a[5], a.hasOwnProperty(5)); }
Object.defineProperty(N.prototype, 7, { value: "ro", writable: false, configurable: true });
{ const a = fill(N, 9); print(a.length, a[7], a.hasOwnProperty(7), a[8]); }
