// A script runs once, and what it declares is there only when it got that far: its code from a file is entered at its loops. tests/jit/saved.sh
// looks whether it is.
let total = 0, late = 0;
for (let i = 0; i < 300000; i++) total = (total + i * 3) & 0xffff;
function called(n) { let s = 0; for (let i = 0; i < n; i++) s += i & 3; return s; }
const first = (o) => o.a + o.b;
class Pair { constructor(a, b) { this.a = a; this.b = b; } }
for (let i = 0; i < 50000; i++) late += first(new Pair(i, 1)) & 7;
print(total, called(100000), late, first({ a: 1, b: 2 }));
