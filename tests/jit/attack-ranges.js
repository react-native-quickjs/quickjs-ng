// What the compiler concludes about ranges, overflow and signs, at the edges of int32 and uint32.
const out = [];
function show(v) {
    if (typeof v === "number") return Object.is(v, -0) ? "-0" : String(v);
    if (typeof v === "string") return JSON.stringify(v);
    if (Array.isArray(v)) return "[" + Array.from({ length: Math.min(v.length, 40) }, (_, i) => i in v ? show(v[i]) : "").join() + "]" + v.length;
    if (ArrayBuffer.isView(v)) return v.constructor.name + "[" + Array.from({ length: v.length ?? 0 }, (_, i) => show(v[i])).join() + "]";
    if (v && typeof v === "object") return "{" + Object.keys(v).map((k) => k + ":" + show(v[k])).join() + "}";
    return String(v);
}
// Warms a new copy of the function with ordinary arguments, then gives it each of the others, and ordinary ones again in between.
function attack(name, make, warm, others) {
    for (let i = 0; i < others.length; i++) {
        const f = make();
        for (let k = 0; k < 120; k++) f(...warm());
        const res = [];
        for (let k = 0; k < 3; k++) {
            for (const args of [others[i](), warm()]) {
                try { res.push(show(f(...args)), show(args[0])); } catch (e) { res.push(e.name); }
            }
        }
        out.push(name + "#" + i + " " + res.join(" "));
    }
}
// a new function each time, with code of its own
const fresh = (f) => () => (0, eval)("(" + f + ")");

const M = 2147483647, N = -2147483648, nums = [0, -0, 1, -1, 2, M, N, M - 1, N + 1, 4294967295, 4294967296, -4294967296, 0.5, -0.5, NaN, Infinity, -Infinity, 9007199254740991, 2 ** 53, 1e21, true, false, null, undefined, "", "5", "x"];
const one = {
    abs: (x) => Math.abs(x), absInt: (x) => Math.abs(x | 0) | 0, neg: (x) => -(x | 0), negInt: (x) => (-x) | 0, clz: (x) => Math.clz32(x), clzU: (x) => 31 - Math.clz32(x), min: (x) => Math.min(x, 0), max: (x) => Math.max(x, -0), minmax: (x) => Math.min(Math.max(x, 0), 7),
    inc: (x) => x + 1, incInt: (x) => (x + 1) | 0, dec: (x) => (x | 0) - 1, dbl: (x) => (x | 0) + (x | 0), square: (x) => (x | 0) * (x | 0), squareInt: (x) => ((x | 0) * (x | 0)) | 0, imul: (x) => Math.imul(x, x), u32: (x) => x >>> 0, u32less: (x) => (x >>> 0) < 5,
    u32sum: (x) => (x >>> 0) + (x >>> 0), u32neg: (x) => -(x >>> 0), u32back: (x) => (x >>> 0) | 0, u32div: (x) => (x >>> 0) / 2, u32mod: (x) => (x >>> 0) % 7, sar: (x) => x >> 31, shr: (x) => x >>> 31, shl: (x) => x << 31, shl32: (x) => x << 32, shlx: (x) => 1 << x, shrx: (x) => -1 >>> x,
    and: (x) => x & 0xff, andNeg: (x) => x & -2, not: (x) => ~x, notnot: (x) => ~~x, mod: (x) => x % 3, modNeg: (x) => (x | 0) % -1, mod8: (x) => (x | 0) % 8, div: (x) => (x | 0) / -1, divInt: (x) => ((x | 0) / 3) | 0, div0: (x) => 1 / (x | 0), mul0: (x) => (x | 0) * 0, mulNeg: (x) => 1 / ((x | 0) * -1),
    floor: (x) => Math.floor(x), ceil: (x) => 1 / Math.ceil(x), round: (x) => Math.round(x), trunc: (x) => Math.trunc(x), sign: (x) => 1 / Math.sign(x), sqrt: (x) => Math.sqrt(x), fround: (x) => Math.fround(x), pow: (x) => x ** 2, pow3: (x) => (x | 0) ** 3, self: (x) => [x === x, x == x, x !== x, x < x, x <= x, x >= x, Object.is(x, x)],
    selfsub: (x) => x - x, selfdiv: (x) => x / x, isNeg: (x) => x < 0, branch: (x) => { if (x > 5 && x < 10) return x - 5; return x > 0 ? 1 : 2; }, cmpNull: (x) => [x == null, x === null, x == undefined, x == 0, x == "", !x], toFixed: (x) => String(+x), plusBool: (x) => x + true, plusNull: (x) => x + null, plusUndef: (x) => x + undefined,
    sums: (x) => { let s = 0; for (let i = 0; i < 4; i++) s += x; return s; }, sumsInt: (x) => { let s = 0; for (let i = 0; i < 5; i++) s = (s + x) | 0; return s; }, down: (x) => { let n = 0; for (let i = x | 0; i > (x | 0) - 3; i--) n++; return n; }, prod: (x) => { let p = 1; for (let i = 0; i < 5; i++) p *= x; return p; },
};
for (const [n, f] of Object.entries(one)) {
    attack(n + " from 3", fresh(f), () => [3], nums.map((x) => () => [x]));
    attack(n + " from 3.5", fresh(f), () => [3.5], nums.map((x) => () => [x]));
}
const two = { add: (a, b) => a + b, sub: (a, b) => a - b, mul: (a, b) => a * b, div: (a, b) => a / b, mod: (a, b) => a % b, addInt: (a, b) => (a + b) | 0, subInt: (a, b) => (a - b) | 0, mulInt: (a, b) => (a * b) | 0, divInt: (a, b) => (a / b) | 0, modInt: (a, b) => ((a | 0) % (b | 0)) | 0, less: (a, b) => [a < b, a <= b, a > b, a >= b, a == b, a === b, a != b],
    lessU: (a, b) => (a >>> 0) < (b >>> 0), mix: (a, b) => (a >>> 0) < (b | 0), shl: (a, b) => a << b, sar: (a, b) => a >> b, shr: (a, b) => a >>> b, min: (a, b) => [Math.min(a, b), Math.max(a, b)], avg: (a, b) => (a + b) >> 1, avgU: (a, b) => (a + b) >>> 1, hyp: (a, b) => Math.hypot(a, b), atan: (a, b) => Math.atan2(a, b), pow: (a, b) => a ** b };
for (const [n, f] of Object.entries(two)) attack("two " + n, fresh(f), () => [6, 3], nums.flatMap((x, i) => [nums[(i * 7 + 3) % nums.length], N, -1, 0].map((y) => () => [x, y])));

console.log(out.join("\n"));
