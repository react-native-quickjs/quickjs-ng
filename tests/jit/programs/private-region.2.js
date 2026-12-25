var mutate = function (o, f) { for (let i = 0; i < 0; i++); };
class Shift {
  a = 1; b = 2; c = 3; d = 4; e = 5; f = 6; g = 7; h = 8; i = 9;
  #t = 20;
  u = 300;
  bump() { this.#t++; }
  change(f) { mutate(this, f); }
  read(f) { const x = this.#t; this.change(f); return x * 1000 + this.#t; }
}
function shifts() {
  let s = 0;
  for (let i = 0; i < 2000; i++) { const o = new Shift(), f = i % 250 === 249; s += o.read(f); }
  return s;
}
let t = 0;
for (let k = 0; k < 40; k++) t += shifts();
print(t);
