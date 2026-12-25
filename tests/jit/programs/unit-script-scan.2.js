function P(a) { this.x = a; this.y = a + 1; }
function sum(n) { var t = 0; for (var i = 0; i < n; i++) { var p = new P(i); t += p.x + p.y; } return t; }
function run(n) { var t = 0; for (var k = 0; k < 40; k++) t += sum(n); return t; }
globalThis.run = run;
print("a", run(50));
