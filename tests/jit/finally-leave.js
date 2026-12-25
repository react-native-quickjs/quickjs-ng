/* Finally blocks that are left by break, continue and return, inside others, in loops of both kinds. */
const log = []; let n = 0;
const run = (name, f) => { let h = 0; for (let i = 0; i < 2500; i++) { let r; try { r = f(i, { a: 1, b: 2, c: i & 3 }, [i & 7, 2, 3]); } catch (e) { r = "!" + e; } h = (h * 31 + String(r).length + (typeof r === "number" ? r : 7)) | 0; } print(name, h); };
run("break in for-in", (i, o) => { try { } finally { for (const p in o) { try { n++; } finally { break; } } } return i; });
run("break in while", (i, o) => { let c = 0; try { c++; } finally { while (o.a) { try { c += 2; } finally { break; } } c += 4; } return c + i; });
run("break in for-of", (i, o, a) => { let c = 0; try { c++; } finally { for (const x of a) { try { c += x; } finally { if (x === 2) break; c++; } } c += 4; } return c; });
run("continue", (i, o, a) => { let c = 0; try { } finally { for (const x of a) { try { c += x; } finally { if (x > 2) continue; c += 100; } c += 1000; } } return c; });
run("continue outer", (i, o, a) => { let c = 0; out: for (let j = 0; j < 4; j++) { try { c++; } finally { for (const x of a) { try { c += x; } finally { if (x === j) continue out; } c += 10; } } c += 1000; } return c; });
run("break outer", (i, o, a) => { let c = 0; out: for (let j = 0; j < 4; j++) { try { c++; } finally { for (const p in o) { try { c += o[p]; } finally { if (o[p] === j) break out; } c += 10; } } c += 1000; } return c; });
run("return", (i, o, a) => { try { return 1; } finally { for (const x of a) { try { n++; } finally { if (x === 3) return x + i; } } } });
run("return through two", (i, o, a) => { let c = 0; try { c = 1; } finally { try { c += 2; } finally { if (i & 1) return c; c += 5; } c += 10; } return c; });
run("throw replaced", (i, o, a) => { let c = 0; for (const x of a) { try { if (x === 2) throw x; c += x; } finally { if (x === 2) continue; c += 50; } } return c; });
run("throw goes on", (i, o, a) => { let c = 0; try { for (const x of a) { try { try { if (x === 2) throw x; } finally { c++; } } finally { c += 10; } } } catch (e) { c += 100 * e; } finally { c *= 2; } return c; });
run("three deep", (i, o, a) => { let c = 0; for (let j = 0; j < 3; j++) try { c++; } finally { try { c += 2; } finally { try { c += 4; } finally { if (j === 1) continue; c += 8; } c += 16; } c += 32; } return c; });
run("own loop", (i) => { let c = 0; if (i % 500) return 0; for (let j = 0; j < 3000; j++) { try { c++; } finally { while (true) { try { c += 2; } finally { if (c % 5) break; c++; } } } } return c; });
print(n);
