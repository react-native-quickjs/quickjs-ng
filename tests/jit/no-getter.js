// a site that meets many shapes reads accessors whose getter was taken away, which leaves their shapes as they are
function read(o) { return o.acc; }
const kinds = [];
for (let k = 0; k < 24; k++) {
  const o = {}; o["a" + k] = k;
  if (k % 3 === 0) o.acc = k;
  else Object.defineProperty(o, "acc", { get: k % 3 === 1 ? () => k : undefined, set(v) { }, configurable: true });
  kinds.push(o);
}
function sum() { let s = 0, none = 0; for (let i = 0; i < 6000; i++) { const v = read(kinds[i % kinds.length]); if (v === undefined) none++; else s += v; } return s + " " + none; }
for (let i = 0; i < 4; i++) print(sum());
for (let k = 1; k < 24; k += 3) Object.defineProperty(kinds[k], "acc", { get: undefined });
for (let i = 0; i < 4; i++) print(sum());
