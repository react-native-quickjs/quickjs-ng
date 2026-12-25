const vals = [1, 1.5, NaN, -0, "s", "a" + Math.random(), undefined, null, true, {}, [], () => 1, Math.max, class { }, Symbol("x"), 10n, 2n ** 80n, new Proxy({}, {}), new Proxy(() => 1, {}), (function () { }).bind(null), new Map(), /x/, new Date(0), function* () { }, async () => 1];
const names = ["number", "string", "undefined", "object", "function", "boolean", "symbol", "bigint"];
function kinds(v) {
  return "" + (typeof v === "number") + (typeof v === "string") + (typeof v == "undefined") + (typeof v !== "object") + (typeof v === "function") + (typeof v != "boolean") + (typeof v === "symbol") + (typeof v === "bigint") + (typeof v === "nonsense");
}
function sw(v) { switch (typeof v) { case "number": return 1; case "string": return 2; case "object": return v ? 3 : 4; case "function": return 5; case "undefined": return 6; default: return 7; } }
function one(v) { if (typeof v === "string") return v.length; if (typeof v !== "number") return -1; return v + 1; }
const out = vals.map(kinds).map(s => s.replace(/true/g, 1).replace(/false/g, 0)); let ok = 0, h = 0;
for (let r = 0; r < 2000; r++) for (let i = 0; i < vals.length; i++) { if (kinds(vals[i]).replace(/true/g, 1).replace(/false/g, 0) === out[i]) ok++; h = (h * 31 + sw(vals[i])) | 0; }
for (let r = 0; r < 3000; r++) h = (h + one("abc") + one(r)) | 0; h = (h + one(null)) | 0;
console.log(out.join(" "), ok, h, names.map(n => vals.filter(v => typeof v === n).length).join());
function rd(a, i) { return a[i]; }
function scan(a) { let i = 0, x, s = 0; while ((x = a[i++]) !== undefined) s += x; return s; }
const A = [1, 2, , 4], B = new Array(8); let u = 0, sum = 0;
for (let i = 0; i < 20000; i++) { const x = rd(A, i & 7); if (x === undefined) u++; else sum += x; if (rd(B, i & 7) === undefined) u++; sum += scan([1, 2, 3, i]); }
console.log(u, sum, rd(A, -1), rd("str", 1), rd({ 1: "o" }, 1), rd(A, 1.5), rd(A, "2"), rd([7], -0));
Array.prototype[2] = "P"; console.log(rd(A, 2), rd([1], 2), rd(A, 5)); delete Array.prototype[2]; console.log(rd(A, 2));
class S extends Array { } S.prototype[1] = "S"; const s = new S(); s.push(5); console.log(rd(s, 0), rd(s, 1), rd(s, 2));
A["-1"] = "neg"; console.log(rd(A, -1));
function str(a, b) { return a + "mid" + b + (a === "k7" ? "!" : "") ; } let L = 0; for (let i = 0; i < 9000; i++) L += str("k" + (i & 15), i).length; console.log(L);
