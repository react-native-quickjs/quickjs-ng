// a constant index whose place is more than 31 bits from the first element: at(), and a read whose array was long enough for it in no run
const f = [(a) => a.at(0x40000000), (a) => a.at(0x10000000), (a) => a[0x20000000], (a) => a[0x7fffffff], (a) => a[0x10000000] + 1, (a) => a[0x20000001] | 0, (a) => a.at(-0x40000000)];
const arrays = [[], [1, 2, 3], [1.5, 2.5]], out = new Set();
for (let k = 0; k < 600; k++) out.add(f.map((g) => arrays.map((a) => String(g(a))).join()).join("|"));
(typeof print === "function" ? print : console.log)([...out].join("\n"));
