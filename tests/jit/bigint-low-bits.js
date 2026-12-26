// asIntN and asUintN of one limb, against the same made with a division.
function eq(a, b, m) { if (a !== b) throw new Error(m + ": got " + String(a) + ", expected " + String(b)); }
function u(n, x) { return BigInt.asUintN(n, x); }
function s(n, x) { return BigInt.asIntN(n, x); }
function slowU(n, x) { var m = 1n << BigInt(n), r = x % m; return r < 0n ? r + m : r; }
function slowS(n, x) { var r = slowU(n, x); return n > 0 && r >= 1n << BigInt(n - 1) ? r - (1n << BigInt(n)) : r; }
var xs = [0n, 1n, -1n, 255n, -256n], k, i, b;
for (b of [31n, 32n, 46n, 47n, 48n, 62n, 63n, 64n, 65n, 127n, 128n, 200n]) xs.push(1n << b, (1n << b) - 1n, -(1n << b), -(1n << b) - 1n, (1n << b) + 0x123456789n);
for (k = 0; k < 3; k++)
    for (i = 0; i < xs.length; i++)
        for (b of [0, 1, 7, 8, 31, 32, 33, 47, 48, 49, 63, 64, 65, 100, 128]) { eq(u(b, xs[i]), slowU(b, xs[i]), "asUintN " + b + " " + xs[i]); eq(s(b, xs[i]), slowS(b, xs[i]), "asIntN " + b + " " + xs[i]); }
eq(u(8.9, 511n), 255n, "fraction"); eq(u("8", 511n), 255n, "text"); eq(u(8, "511"), 255n, "text value"); eq(u(1, true), 1n, "boolean");
for (b of [-1, 2 ** 53]) { i = ""; try { u(b, 1n); } catch (e) { i = e.name; } eq(i, "RangeError", "bits " + b); }
i = ""; try { u(8, 1); } catch (e) { i = e.name; } eq(i, "TypeError", "a number");
