// `%` of whole numbers and others, with every sign, at the ends of what a double holds exactly, against the remainder worked out with BigInt.
var log = typeof console !== "undefined" ? console.log : print, bad = 0;
var ns = [0, -0, 1, -1, 2, 3, -3, 7, 10, 2147483647, 2147483648, -2147483648, 4294967295, 4294967296, 4294967297, -4294967296, 1e15, 9007199254740991, -9007199254740991, 9007199254740992, 9007199254740994, 1e300,
    0.5, -0.5, 1.5, 2.25, 1e-300, 5e-324, NaN, Infinity, -Infinity];
function mod(a, b) { return a % b; }
function want(a, b) {
    if (a !== a || b !== b || b === 0 || a === Infinity || a === -Infinity) return NaN;
    if (b === Infinity || b === -Infinity) return a;
    if (!Number.isInteger(a) || !Number.isInteger(b)) return null;
    var r = Number(BigInt(a) % BigInt(b)); return r === 0 ? (a < 0 || Object.is(a, -0) ? -0 : 0) : r;
}
for (var q = 0; q < 200; q++) for (var a of ns) for (var b of ns) { var w = want(a, b), g = mod(a, b); if (w !== null && !Object.is(w, g)) { bad++; if (bad < 5) log(a + " % " + b + " = " + g + ", not " + w); } }
var s = 0; for (var i = 1; i < 20000; i++) s += (i * 429496.5 * 2) % (i & 63 | 1) + (i * 0.75) % 1;
log(bad, s, 5.5 % 2, -5.5 % 2, 1e17 % 7, 1e300 % 3);
