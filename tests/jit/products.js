// products with constants that do not fit an int32, in straight code and between loops
var out = [];
for (const k of [3, 5, 7, 9, 15, 17, 31, 65535, 65537, 1073741823, 1073741824, 1073741825, 2147483647, -1, -2147483648, -3])
  for (const loop of [0, 1]) {
    const f = new Function("c", loop ? "let m = c; for (let i = 0; i < 3; i++) { } m *= " + k + "; for (let i = 0; i < 9; i++) { } return 3 + m;" : "return c * " + k + " + 3;");
    for (let i = 0; i < 3000; i++) f(1);
    for (const c of [2, 4, 3, 1 << 30, -(1 << 30), 65536, -65536, 32768, 0, 5, -2147483648, 2147483647]) { const r = f(c), w = Number(BigInt(c) * BigInt(k) + 3n); if (r !== w) out.push(k + (loop ? "L" : "") + "*" + c + "=" + r + " not " + w); }
  }
if (out.length) throw new Error(out.length + " wrong: " + out.slice(0, 6).join("; ")); print("products ok");
