// Matchers and the text functions: lastIndex anywhere, text and pattern changed by what they call.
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

const ends = [-1, 0, 3, 7, 8, 9, 100, 2147483647, 4294967296, NaN, "2", null, 1.5, -Infinity, Infinity];
for (const re of ["/b/g", "/b/y", "/(b)(c)?/gd", "/[a-c]+/gi", "/$/g", "/(?<=a)b/g", "/\\bab/y", "/(?:)/gu", "/\\u{1f600}|b/gu", "/^b/gm", "/(a|b)*?c/g", "/(\\w)\\1/g", "/.{2,3}/gs"])
    attack(re, fresh((0, eval)(`(s, i) => { const r = ${re}; r.lastIndex = i; const m = r.exec(s); return [m && m[0], m ? m.index : "none", r.lastIndex, r.test(s), r.lastIndex]; }`)), () => ["abcabcab", 0], ends.flatMap((e) => [() => ["abcabcab", e], () => ["\ud83d\ude00b\nb", e], () => ["", e], () => ["\ude00".repeat(3) + "b", e]]));
attack("replace callback", fresh((s, f) => s.replace(/b(c)?/g, f)), () => ["abcabcab", (m) => m + m], [() => ["abcabcab", (m, c, i, all) => { all.replace(/b/g, "z"); return i; }], () => ["abab", () => undefined], () => ["abab", () => { throw new TypeError(); }], () => ["b".repeat(300), (m, c, i) => "x".repeat(i % 7)], () => ["abab", "$&$1$$$`$'$2"]]);
attack("shared pattern", () => { const r = /b/g; return (s, f) => { r.lastIndex = 0; const out = s.replace(r, () => { f(r); return "-"; }); return [out, r.lastIndex]; }; }, () => ["abab", () => {}], [() => ["abab", (r) => { r.lastIndex = 99; }], () => ["abab", (r) => { r.exec("bbbbbb"); }], () => ["abab", (r) => { r.compile("a", "g"); }]]);
attack("compile between", () => { const r = /b/g; return (s, f) => { r.lastIndex = 0; const a = r.test(s); f(r); const b = r.test(s); return [a, b, r.lastIndex]; }; }, () => ["abab", () => {}], [() => ["abab", (r) => { r.compile("(x)|(y)|(a)", "y"); }], () => ["abab", (r) => { r.lastIndex = { valueOf() { r.compile("a"); return 1; } }; }]]);
attack("exec replaced", fresh((s, r) => [s.replace(r, "-"), r.test(s), String(s.match(r))]), () => ["abab", /b/g], [() => { const r = /b/g; let n = 0; r.exec = () => (n++ % 2 ? null : Object.assign(["zz"], { index: 1000 })); return ["abab", r]; }, () => { const r = /b/; r.exec = () => ({ length: -1, index: -5 }); return ["abab", r]; }]);
attack("split", fresh((s, r, n) => s.split(r, n)), () => ["a,b,c", /,/, 9], [["", /,/, 9], ["abc", /(?:)/, 2], ["abc", /(b)/, -1], ["a\ud83d\ude00b", /(?:)/u, undefined], ["abc", "", 2], ["abc", undefined, 5]].map((e) => () => e));
attack("matchAll", fresh((s, r) => Array.from(s.matchAll(r), (m) => m.index + m[0])), () => ["abab", /b/g], [() => ["abab", /(?:)/g], () => ["\ud83d\ude00", /(?:)/gu], () => ["abab", /b/]]);
attack("cut", fresh((s, i, j) => [s.slice(i, j), s.substring(i, j), s.substr(i, j), s.indexOf("b", i), s.lastIndexOf("b", j), s.startsWith("a", i), s.padStart(j & 15, "-")]), () => ["abcabcab", 1, 3], ends.flatMap((e, i) => [() => ["abcabcab", e, ends[(i * 4 + 1) % ends.length]], () => ["\u1234b\ud83d", ends[(i * 7 + 2) % ends.length], e]]));

console.log(out.join("\n"));
