class T { constructor(s) { this.input = s; this.pos = 0; } more() { return this.pos < this.input.length; } step() { this.pos++; } }
let n = 0;
for (let k = 0; k < 300; k++) { const t = new T("some text, " + k); while (t.more()) { t.step(); n++; } }
const f = s => s.length, g = (a, b) => { const l = a; let c = 0; for (let i = 0; i < 10; i++) c += l.length + b.x.length; return c; };
for (let i = 0; i < 20000; i++) n += f("abc" + (i & 7)) + g("xy", { x: "abcd" });
for (let i = 0; i < 9000; i++) n += f(i % 100 == 99 ? [1, 2] : "ab") + g(i % 50 == 1 ? { length: 7 } : "xy", { x: i % 40 == 3 ? [] : "abcd" });
print(n);
