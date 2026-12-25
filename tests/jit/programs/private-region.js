let traps = 0;
const counted = {
  get(t, k, r) { traps++; return Reflect.get(t, k, r); },
  getOwnPropertyDescriptor(t, k) { traps++; return Reflect.getOwnPropertyDescriptor(t, k); },
  getPrototypeOf(t) { traps++; return Reflect.getPrototypeOf(t); },
  ownKeys(t) { traps++; return Reflect.ownKeys(t); },
};
class Over { #u = 1; #o = 2; u() { return this.#u; } o() { return this.#o; } }
var hook = function () { };
function viaProxy(v, w) {
  let s = 0;
  for (let i = 0; i < 20000; i++) { const x = i & 1 ? v : w; s += x.u() + x.o(); }
  return s;
}
hook();
let t = 0;
for (let k = 0; k < 40; k++) t += viaProxy(new Over(), new Over());
print(t + ":" + traps);
