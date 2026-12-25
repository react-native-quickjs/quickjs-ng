function Big(i) {
  this.a = i; this.b = 1; this.c = 2; this.d = 3; this.e = 4; this.f = 5; this.g = 6; this.h = 7; this.i = 8; this.j = 9; this.k = 10; this.l = 11;
}
function more(n) {
  let s = 0, o;
  for (let i = 0; i < n; i++) { o = new Big(i); o.m = 12; o.n = 13; o.o = 14; o.p = 15; o.q = 16; o.r = 17; s += o.a + o.l + o.r; }
  return s;
}
function Half(i) { this.a = i; this.b = 1; this.c = 2; this.d = 3; this.e = "e" + i; this.f = 5; }
const kept = [];
function keep(n) {
  for (let i = 0; i < n; i++) {
    const o = new Half(i); o.g = 1; o.h = 2; o.i = "i" + i; o.j = 4; o.k = 5; o.l = 6; o.m = 7; o.n = 8; o.o = 9; o.p = 10; o.q = "q" + i; o.r = 12; o.s = 13; o.t = "t" + i;
    if (i % 7 === 0) kept.push(o);
  }
  return kept.length;
}
let t = 0;
for (let k = 0; k < 40; k++) t += more(100) + keep(20);
print(t, kept.length, kept.every((o) => Object.keys(o).length === 20 && o.e === "e" + o.a && o.i === "i" + o.a && o.q === "q" + o.a && o.t === "t" + o.a && o.p === 10));
