// what the compiler takes from the values seen: calls of functions it does not know, spread and binding patterns over arrays, products and
// sums of ints, `instanceof`, `in`, names of functions, try blocks, and going back into compiled code after leaving it
const out = [];
function note(...a) { out.push(a.map(x => typeof x === "number" && Object.is(x, -0) ? "-0" : String(x)).join(" ")); }

// unknown callees: any arity, `this`, `arguments`, classes, bound functions, natives
const callees = [
  function (a, b) { return a + b; }, (a) => a * 2, function (a, b, c) { return String(c); }, function () { return arguments.length; },
  function (...r) { return r.length; }, Math.max, function (a) { return this === undefined ? "strict" : typeof this; }, (a, b = 7) => b,
  function (a, b) { return a - b; }.bind(null, 100), String, async function () {}, function* () {}, (a) => { throw new RangeError("r" + a); },
];
function callAll(i) { const f = callees[i % callees.length]; try { const r = f(i, 3); return typeof r === "object" ? "o" : r; } catch (e) { return e.name + e.message; } }
{ let s = ""; for (let i = 0; i < 6000; i++) { const r = callAll(i); if (i % 503 === 0) s += r + ","; } note("callees", s); }
class NoCall { constructor(a) { this.a = a; } }
{ let s = 0; const g = [(a) => a, (a) => a + 1, (a) => a + 2, (a) => a + 3, (a) => a + 4, NoCall];
  for (let i = 0; i < 5000; i++) { try { s += g[i > 4900 ? i % 6 : i % 5](i); } catch (e) { s += e instanceof TypeError ? 1000000 : 0; } } note("class", s); }

// spread
function sum(a, b, c, d) { return a + "," + b + "," + c + "," + d; }
function spread(x, r) { return sum(x, ...r); }
function rest(...r) { return r.length + ":" + r.join("|"); }
function spread2(r, q) { return rest(...r, ...q); }
{ let s = "", r = [1, 2]; for (let i = 0; i < 4000; i++) s = spread(i, r); note(s);
  for (let i = 0; i < 400; i++) s = spread(i, i & 1 ? [1, 2, 3] : [4]); note(s);
  for (let i = 0; i < 4000; i++) s = spread2(r, [i, 5]); note(s);
  note(spread(0, [, 2]), spread(0, "ab"), spread(0, new Set([7, 8])));
  const own = [1, 2]; own[Symbol.iterator] = function* () { yield 9; }; note(spread(0, own)); }
class Arr2 extends Array { [Symbol.iterator]() { return ["x", "y"][Symbol.iterator](); } }
note(spread(0, Arr2.from([1, 2])));

// binding patterns
function two(p) { const [a, b] = p; return a + b; }
function swap(a, b) { [a, b] = [b, a]; return a * 10 + b; }
function short_(a) { const [x, y, z] = [a]; return String(x) + y + z; }
{ let s = 0; for (let i = 0; i < 5000; i++) s += two([i, 1]) + swap(i, 2); note("two", s, short_(4));
  for (let i = 0; i < 3000; i++) short_(i); note(short_(5), two([1]), two(["a", "b", "c"]), two("xy"));
  const h = [, 5]; note(two(h)); }
{ // an iterator with `return` sees that it is closed
  let closed = 0; const it = { [Symbol.iterator]() { return { next() { return { value: 1, done: false }; }, return() { closed++; return {}; } }; } };
  let s = 0; for (let i = 0; i < 2000; i++) s += two(i > 1990 ? it : [1, 2]); note("closed", closed, s); }

// ints: overflow, -0, sums that pass 2^31 and 2^32, products near 2^53
function mul(a, b) { return a * b; }
function masked(a, b) { const x = (a & 0x3fff) * (b >> 14); return x; }
function maskedSum(a, b, c) { const m = (a & 0x3fff) * (b >> 14) + (c & 0xff) * (b >> 20); return [m, m >> 14]; }
function hash(a) { let h = 0; for (let i = 0; i < a.length; i++) h = (h * 31 + a[i]) | 0; return h; }
function hash2(a) { let h = 7; for (let i = 0; i < a.length; i++) h = (h * 1664525 + a[i] - 3) | 0; return h; }
function add3(a, b, c) { return (a + b + c) | 0; }
function add3u(a, b, c) { return (a - b + c) >>> 0; }
function add2(a, b) { return (a + b - 1.5) | 0; }
{ const v = [0, 1, -1, 5, 16383, -16384, 0x7fffffff, -0x80000000, 0x40000000, 123456789, -987654321]; let s = 0, t = [];
  for (let k = 0; k < 300; k++) for (const a of v) for (const b of v) { s = (s + masked(a, b)) | 0; s ^= add3(a, b, a) ^ add3u(a, b, b) ^ add2(a, b); s = (s + maskedSum(a, b, a)[1]) | 0; }
  note("ints", s); for (const a of v) for (const b of v) t.push(masked(a, b), add3(a, b, a), add3u(a, b, b), add2(a, b), maskedSum(a, b, 0)[0], mul(a, b));
  note(t.map(x => Object.is(x, -0) ? "-0" : x).join(" ")); for (let i = 0; i < 300; i++) { hash(v); hash2(v); } note(hash(v), hash2(v)); }
function am(i, x, w, j, c, n) { const xl = x & 0x3fff, xh = x >> 14; while (--n >= 0) { let l = w[i] & 0x3fff; const h = w[i++] >> 14; const m = xh * l + h * xl; l = xl * l + ((m & 0x3fff) << 14) + w[j] + c; c = (l >> 28) + (m >> 14) + xh * h; w[j++] = l & 0xfffffff; } return c; }
function useAm(x) { const w = []; for (let i = 0; i < 40; i++) w[i] = (i * 7654321) & 0xfffffff; let c = 0; for (let i = 0; i < 10; i++) c ^= am(0, (x + i) & 0xfffffff, w, 20, 0, 20); return c + ":" + w[25] + ":" + w[39]; }
{ let s; for (let i = 0; i < 600; i++) s = useAm(i * 99991); note(s); }

// instanceof, in
class A {} class B extends A {} class C {} function F() {} const bf = F.bind(null); const odd = { [Symbol.hasInstance](x) { return x === 1; } };
function inst(o, k) { return o instanceof k; }
function has(k, o) { return k in o; }
{ const os = [new A, new B, new C, new F, [], {}, 5, null, "s", Object.create(null), new Proxy(new B, {})], ks = [A, B, C, F, bf, odd, Array, Object]; let s = "";
  for (let r = 0; r < 60; r++) { s = ""; for (const o of os) for (const k of ks) s += inst(o, k) ? 1 : 0; } note(s);
  F.prototype = A.prototype; note(inst(new B, F), inst({}, F)); F.prototype = 3; try { inst({}, F); } catch (e) { note(e.name); } note(inst(3, F)); try { inst({}, {}); } catch (e) { note(e.name); }
  const hs = [{ x: 1 }, [1, 2], new B, Object.create({ y: 1 }), "s" + 1, new Uint8Array(2), new Proxy({ x: 1 }, {})], ns = ["x", "y", "0", "length", "toString", 1, "-0"]; let n = 0;
  for (let r = 0; r < 60; r++) { s = ""; for (const h of hs) for (const k of ns) { try { s += has(k, h) ? 1 : 0; } catch (e) { s += "T"; } } } note(s); }

// names, closures in loops, try in loops
function names() { let s = ""; for (let i = 0; i < 300; i++) { const f = () => i, g = function () { return f; }, h = class {}; s = f.name + g.name + h.name + f() + (g() === f); } return s; }
note(names(), Object.getOwnPropertyDescriptor(((k) => { const q = () => k; return q; })(1), "name").configurable);
// the function that is given its name stays the value of its register
function Sheet() { this.sheet = { rules: 1, ins: function () {} }; }
{ let bad = 0; for (let i = 0; i < 20000; i++) { const s = new Sheet().sheet; if (typeof s.ins !== "function" || s.ins.name !== "ins") bad++; } note("sheet", bad); }
function tries(n) { let s = 0; for (let i = 0; i < n; i++) { try { if (i % 97 === 0) throw i; try { s = (s + i) | 0; } finally { s ^= 1; } } catch (e) { s = (s + e * 3) | 0; } } return s; }
note(tries(5000), tries(10));

// rest parameters of functions that are not built into their caller
class Vis { constructor() { this.a = [1, 2]; } visit(i, f, ...args) { const r = f(this.a[i], ...args); if (r) this.a[i] = r; return args.length; } }
function rst(e, ...t) { t.push(e); return t; }
function rst0(...t) { let s = 0; for (const x of t) s += typeof x === "number" ? x : 1000; return s + ":" + t.length; }
function rst2(a, b, ...t) { return this === globalThis ? t.length : [a, b, t.join("-")].join(); }
{ const v = new Vis, fs = [(a, b, c) => 0, (a, b) => a, (...q) => q.length, function () { return arguments.length; }, (a) => { if (a === 77) throw 5; }];
  const calls = [rst, rst0, rst2, (...q) => q, (a, ...q) => q]; let s = 0, t = "";
  for (let k = 0; k < 6000; k++) { s += v.visit(k & 1, fs[k % 5], 5, 6, 7) + v.visit(k & 1, fs[k % 3]); const f = calls[k % 5]; const r = k % 7 === 0 ? f() : k % 7 === 1 ? f(k) : k % 7 === 2 ? f(k, "s", 3) : f.call({}, 1, 2, k, 4.5);
    if (k % 701 === 0) t += JSON.stringify(r) + ";"; s += Array.isArray(r) ? r.length : 0; } note("rest", s, t);
  function deep(n, ...r) { return n === 0 ? r.length : deep(n - 1, n, ...r); } let d = 0; for (let k = 0; k < 400; k++) d += calls[0] === rst ? deep(k % 9, k) : 0; note("deep", d); }
// `arguments`, built in and on its own
function ar0() { let s = ""; for (let i = 0; i < arguments.length; i++) s += arguments[i] + "|"; return s; }
function ar1(a, b) { "use strict"; const n = arguments.length, x = arguments; a = 9; return n + ":" + x[0] + ":" + a + ":" + b; }
function ar2(a) { a = 7; return arguments[0] + ":" + arguments.length; }
function ar3() { return Array.prototype.slice.call(arguments, 1).join(); }
function ar4() { return ar0.apply(null, arguments) + (() => arguments.length)(); }
function ar5(...r) { return arguments.length + r.length; }
function ar6() { try { return arguments.callee === ar6; } catch (e) { return e.name; } }
{ const fs = [ar0, ar1, ar2, ar3, ar4, ar5, ar6]; let s = "", h = 0;
  for (let k = 0; k < 9000; k++) { const f = fs[k % 7], r = k % 5 === 0 ? f() : k % 5 === 1 ? f(k) : k % 5 === 2 ? f(k, "z") : f(1, 2, k, null); h = (h * 31 + String(r).length) | 0; if (k % 907 === 0) s += r + ";"; }
  let t = ""; for (let k = 0; k < 3000; k++) t = ar0(1, k) + ar1(k) + ar1(k, 2, 3) + ar2() + ar2(k, 1) + ar3(k, 5, 6) + ar5(1, 2) + ar4(3); note("arguments", h, s, t); }
// `yield*` of generators with and without a yield
{ let log = "";
  const O = { t: 1,
    a: function* (s) { s.n += this.t; }, b: function* (s) { s.n++; return s.n; }, c: function* (s) { yield s.n; return 5; },
    d: function* (s, k = (s.n += 2)) { return k; }, e: function* (s) { if (s.n % 7 === 3) throw new Error("e" + s.n); s.n++; }, f(s) { return [s.n, 2]; },
    g: function* (s) { return { value: s.n, done: false }; }, h: function* () { return arguments.length; }, i: function* (s) { return yield* O.b(s); } };
  function* drive(s, names, n) {
    let r = 0;
    for (let k = 0; k < n; k++) {
      const m = names[k % names.length];
      try { const v = yield* O[m](s); r = (r * 3 + (typeof v === "object" ? v.value : v === undefined ? 1 : v)) | 0; }
      catch (e) { r = (r + 100) | 0; s.n += 10; if (k > n - 12) log += e.stack.split("\n").map(l => l.trim()).join("<") + ";"; }
    }
    return r;
  }
  const run = (names, n) => { const s = { n: 0 }; const it = drive(s, names, n); let y = 0, r; while (!(r = it.next(y)).done) y = (y + r.value) & 1023; return [r.value, s.n, y].join(); };
  let out = run(["a", "b"], 5000) + "/" + run(["a", "b", "d", "e", "g", "h", "i"], 7000) + "/" + run(["a", "c", "f", "b"], 6000) + "/" + run(["e"], 3000);
  O.b.prototype.next = function () { return { value: 77, done: true }; };
  out += "/" + run(["b", "a"], 4000); delete O.b.prototype.next; out += "/" + run(["b"], 3000);
  const F = [function* (s) { s.n++; }, function* () { return this === undefined || typeof this; }, function* (s) { yield s.n; }, function* (s) { try { return s.n; } finally { s.n += 2; } }];
  function* plain(s, n) { let r = 0; for (let k = 0; k < n; k++) { const v = yield* F[k & 3](s); r = (r * 3 + (v === undefined ? 1 : v === "object" ? 9 : +v)) | 0; } return r; }
  { const s = { n: 0 }; let r, y = 0; const it = plain(s, 8000); while (!(r = it.next()).done) y = (y + r.value) | 0; out += "/" + [r.value, y, s.n].join(); }
  note("yield*", out, log); }
// sort with a comparator: the calls it gets, their order, and what stays when it throws or meddles
{ let seen = 0, k = 0;
  const srt = (a, m) => a.sort((x, y) => { seen = (seen * 31 + x.k * 7 + y.k) | 0; if (m > 0 && --m === 0) throw new Error("stop"); return x.k % 5 - y.k % 5; });
  const odd = (a, w) => a.sort((x, y) => w === 0 ? x > y : w === 1 ? undefined : w === 2 ? NaN : w === 3 ? String(x - y) : { valueOf() { seen++; return y - x; } });
  const cut = (a, how) => a.sort((x, y) => { if (how === 1 && a.length > 3) a.length = 3; if (how === 2) a[9] = 1; if (how === 3) Object.freeze(a); return y < x ? -1 : 1; });
  let out = "";
  for (let i = 0; i < 6000; i++) {
    const n = i % 97 === 0 ? 40 : i % 12, a = [], b = [];
    for (let j = 0; j < n; j++) { k = (k * 1103515245 + 12345) & 0x7fffffff; a.push({ k: k >> 8 & 63, j }); b.push(k >> 9 & 31); }
    try { const r = srt(a, i % 50 === 7 ? 4 : 0); if (r !== a) out += "?"; } catch (e) { if (i > 5900) out += e.stack.split("\n").map(l => l.trim().replace(/:\d+\)$/, ")")).join("<") + ";"; }
    seen = (seen * 17 + a.reduce((p, x) => (p * 13 + x.k + x.j) | 0, 0)) | 0;
    odd(b, i % 5); seen = (seen * 17 + b.reduce((p, x) => (p * 13 + x) | 0, 0)) | 0;
  }
  for (let i = 0; i < 3000; i++) { const a = [3, 1, 2, 5, 4]; try { cut(a, i > 2500 ? i % 4 : 0); } catch (e) { if (i > 2990) out += e.name + ":" + e.message; } seen = (seen * 7 + a.length + (a[0] || 0)) | 0; if (i > 2992) out += a.join() + ";"; }
  { const big = []; for (let i = 0; i < 4000; i++) { try { [1, 2].sort(i < 3990 ? (x, y) => y - x + 0 * i : (x, y) => 1n); } catch (e) { big.push(e.name); } } out += big.join(); }
  note("sort", seen, out); }
// anchored patterns, asked and matched
{ const res = [/^[a-c]+/, /^\d/, /^(?:x|y)?z/, /^/, /^$/, /^a|b/, /^\s*#/, /^[a-c]/i, /^q/g, /^q/y, /^\u00e9/, /^(?!a)b/, /^[^a]/m], ts = ["abc", "", "123", "yz", "zb", "  #x", "ABC", "qq", "\u00e9t", "\u4e2d", "b\nq"]; let s = "";
  function ask(r, t) { const m = t.match(r); return (m ? m[0] + "," + m.index : "-") + (r.test(t) ? 1 : 0) + r.lastIndex + ((r.exec(t) || "n") + "") + r.lastIndex; }
  for (let k = 0; k < 60; k++) { s = ""; for (const r of res) for (const t of ts) s += ask(r, t) + " "; } note("anchored", s);
  const own = /^d/; own.exec = () => ["mine"]; note(ask(own, "x")); for (const r of res) r.lastIndex = 3; note(res.map(r => ask(r, "abq")).join(" ")); }
// functions only the engine calls
{ let n = 0; const p = new Proxy({ a: 1 }, { get(t, k) { n++; if (k === "bad") throw new Error("bad" + n); return k in t ? t[k] : k + n; }, has(t, k) { n++; return k === "b"; } }); let s = "";
  function look(o, k) { return o[k]; } for (let k = 0; k < 9000; k++) { const v = look(p, k % 3 ? "a" : "c"); if (k % 1501 === 0) s += v + ("b" in p) + ","; } try { look(p, "bad"); } catch (e) { s += e.message; } note("proxy", s, n); }
// many ways through one loop: left and entered again
function ways(n) { let s = 0, t = ""; for (let i = 0; i < n; i++) { switch (i < 3000 ? 0 : i % 7) { case 0: s += i; break; case 1: s += "ab".charCodeAt(i & 1); break; case 2: t = "k" + i; break;
  case 3: s += t.length; break; case 4: s -= [i, 2].length; break; case 5: s += { a: i }.a & 7; break; default: s = s % 1000003; } } return s + t; }
note(ways(9000), ways(9000));
function lex(s) { const r = []; const re = [/^[a-z]+/, /^[0-9]+/, /^\s+/, /^[-+*]/]; while (s.length) { let m; if (m = s.match(re[0])) r.push(m[0]); else if (m = s.match(re[1])) r.push(+m[0]); else if (m = s.match(re[2])) ;
  else if (m = s.match(re[3])) r.push(() => m[0]); else throw "x"; s = s.slice(m[0].length); } return r.length; }
{ let s = 0; for (let i = 0; i < 60; i++) s += lex("abc def ghi ".repeat(20) + "12 + 7 - x " + i); note(s); }
function pushes(n) { const a = []; for (let i = 0; i < n; i++) { a.push(i); if (i === 3) a.length = 2; } return a.length + ":" + a[a.length - 1] + ":" + a[1]; }
for (let i = 0; i < 200; i++) pushes(i % 50); note(pushes(3), pushes(17), pushes(40), pushes(1000));
{   // regexp literals that only a builtin sees
    const out = [];
    const t = s => /^a+b?$/.test(s), m = s => { const r = s.match(/(\d+)-(\d+)/); return r ? r[1] + r[2] + r.index : "none"; };
    const g = s => (s.match(/[a-c]/g) || []).join(""), x = s => { const r = /(?<q>x)y/.exec(s); return r ? r.groups.q + r.index : "-"; };
    const st = s => /b/y.test(s) + "," + /b/g.test(s), rp = s => s.replace(/a/g, "<$&>").replace(/b/, "[$`]");
    const fn = (s, d) => s.replace(/a|b/g, c => d ? "(" + fn(s, d - 1) + ")" : c + c);
    const esc = (s, k) => { const r = /c/g; const q = r.test(s); if (k) return [q, r.lastIndex, r.test(s), r.source, r === r]; return q; };
    const loop = s => { let n = 0; const r = /a/g; while (r.test(s)) n++; return n; };
    const obj = o => /5/.test(o), two = s => { const a = /a/, b = /a/; return a === b || a.test(s); };
    const all = (s, k) => [t(s), m(s), g(s), x(s), st(s), rp(s), fn(s.slice(0, 3), 2), esc(s, k), loop(s), obj({ toString() { return obj("5") + s; } }), obj(5), two(s)].join("|");
    for (let i = 0; i < 4000; i++) all(["aab", "12-345", "abcxy", "", "bca", "\u1234ab"][i % 6], i % 50 === 0);
    for (const s of ["aab", "12-345", "abcxy", "", "bca", "\u1234ab"]) out.push(all(s, 1), all(s, 0));
    const seen = [], exec = RegExp.prototype.exec;
    RegExp.prototype.exec = function (s) { seen.push(this); this.lastIndex = 0; this.tag = 1; return exec.call(this, s); };
    out.push(t("aab"), t("aab"), m("1-2"), x("xy"), new Set(seen).size, seen.length, seen.every(r => Object.keys(r).join() === "tag"));
    RegExp.prototype.exec = exec;
    out.push(t("aab"), m("1-2"), x("xy"));
    try { (s => s.replaceAll(/a/, "b"))("a"); } catch (e) { out.push(e.name); }
    console.log(out.join(" "));
}
{   // strings put together piece by piece
    const mk = n => { let s = ""; for (let i = 0; i < n; i++) s += "part" + i + (i % 97 === 5 ? "\u20ac" : ","); return s; };
    const sum = s => { let h = 0; for (let i = 0; i < s.length; i++) h = (h * 31 + s.charCodeAt(i)) | 0; return h; };
    const cp = s => { let h = 0; for (let i = 0; i < s.length; i += 7) h = (h * 31 + s.codePointAt(i)) | 0; return h; };
    const ix = s => { let h = 0; for (let i = 0; i < s.length; i += 3) if (s[i] === "p") h += i; return h; };
    const ca = s => { let h = 0; for (let i = 0; i < s.length; i += 3) if (s.charAt(i) === "a") h += i; return h; };
    const tail = n => { let s = "", h = 0; for (let i = 0; i < n; i++) { s += i % 10 ? "x" + i : "\n" + i; if (s[s.length - 1] === "3") h++; if (s.charCodeAt(s.length - 1) === 52) h += 2; } return h + s.length; };
    const len = (a, b) => (a + b).length + (b + a + b).length, both = (x, y) => { const s = x + y; return s.length + s + s.length; };
    const out = [];
    for (let k = 0; k < 40; k++) out.push(sum(mk(300 + k)), cp(mk(200 + k)), ix(mk(90 + k)), ca(mk(60 + k)));
    let q = 0;
    for (let k = 0; k < 9000; k++) q += len("abc" + k, "defghijklmnopqrstuvwxyz0123456789") + both("ab" + k, k & 64 ? "\u20ac" : "z").length;
    for (const v of ["", "a", 5, undefined, null, { length: 3, charCodeAt() { return 9; } }, ["x", "y"]]) for (const f of [sum, cp, ix, ca]) try { out.push(f(v)); } catch (e) { out.push(e.message); }
    out.push(tail(4000), tail(50), q);
    console.log(out.join(" "));
}
{   // slice, splice, concat and typed arrays of plain arrays
    const out = [], J = v => ArrayBuffer.isView(v) ? v.constructor.name + "[" + Array.from(v) + "]" : JSON.stringify(v);
    const sl = (a, x, y) => a.slice(x, y), s0 = a => a.slice(), s1 = (a, x) => a.slice(x), sp = (a, x, y) => { const r = a.splice(x, y); return J(r) + J(a) + a.length; };
    const cc = (a, b) => a.concat(b), c3 = (a, b, c) => a.concat(b, c, 7), c0 = a => a.concat();
    const T = [Int8Array, Uint8Array, Uint8ClampedArray, Int16Array, Uint16Array, Int32Array, Uint32Array, Float32Array, Float64Array], ta = (C, a) => new C(a);
    const arrs = [[], [1, 2, 3], [1.5, -2, 3e9, NaN, -0, 4294967297, 255.5], ["a", { b: 1 }, [2]], [1, , 3], Array.from({ length: 100 }, (x, i) => i * 3)];
    const idx = [undefined, 0, 1, -1, 2.7, -2.7, 1e10, -1e10, NaN, "1", 50];
    const go = k => {
        const a = arrs[k % arrs.length], b = arrs[(k * 7 + 1) % arrs.length], x = idx[k % idx.length], y = idx[(k / 11 | 0) % idx.length];
        const r = [J(sl(a, x, y)), J(s0(a)), J(s1(a, x)), sp(a.slice(), x, y), sp(s0(b), 0, 1), J(cc(a, b)), J(c3(a, "q", b)), J(c0(a)), J(cc(a, null)), J(cc(b, a).splice(1, 2))];
        try { r.push(J(ta(T[k % 9], a))); } catch (e) { r.push(e.message); }
        return r.join();
    };
    let h = 0;
    for (let i = 0; i < 6000; i++) { const s = go(i); if (i < 130) out.push(s); for (let j = 0; j < s.length; j += 5) h = (h * 31 + s.charCodeAt(j)) | 0; }
    out.push(h);
    const fr = Object.freeze([1, 2, 3]); try { sp(fr, 0, 1); } catch (e) { out.push(e.name); }
    const ne = Object.preventExtensions([1, 2, 3]); out.push(sp(ne, 0, 1));
    class Sub extends Array {} const q = Sub.from([1, 2, 3]); out.push(sl(q, 1) instanceof Sub, cc(q, [1]) instanceof Sub, J(cc([0], q)));
    const spread = { length: 2, 0: "x", 1: "y", [Symbol.isConcatSpreadable]: true }, no = [5, 6]; no[Symbol.isConcatSpreadable] = false; out.push(J(cc([0], spread)), J(cc([0], no)));
    Array.prototype[Symbol.isConcatSpreadable] = false; out.push(J(cc([1], [2]))); delete Array.prototype[Symbol.isConcatSpreadable]; out.push(J(cc([1], [2])));
    const C = Array.prototype.constructor; Array.prototype.constructor = { [Symbol.species]: function (n) { this.n = n; } }; out.push(J(sl([1, 2, 3], 1)), J(sp([1, 2, 3], 1, 1))); Array.prototype.constructor = C; out.push(J(sl([1, 2, 3], 1)));
    const it = Array.prototype[Symbol.iterator]; Array.prototype[Symbol.iterator] = function* () { yield 9; }; out.push(J(ta(Int32Array, [1, 2]))); Array.prototype[Symbol.iterator] = it; out.push(J(ta(Int32Array, [1, 2])));
    console.log(out.join(" "));
}
class HomeA { a() { return "A" + this.v; } get g() { return 1; } static s() { return "S"; } }
class HomeB extends HomeA { #p = 3; constructor(v) { super(); this.v = v; } a() { return super.a() + "B" + super.g + this.#m(); } #m() { return this.#p++; } static s() { return super.s() + "T"; } }
{ let r = ""; const o = new HomeB(5); for (let i = 0; i < 5000; i++) r = o.a() + HomeB.s(); console.log(r); }

// methods far up the prototype chain, for objects of several shapes, and what happens when something comes between
{ class A0 { m(x) { return x + 1; } get g() { return this.k; } } class A1 extends A0 {} class A2 extends A1 {} class A3 extends A2 {} class A4 extends A3 {}
  class P extends A4 { constructor() { super(); this.k = 1; } } class Q extends A4 { constructor() { super(); this.j = 5; this.k = 2; } } class R extends A3 { constructor() { super(); this.z = 0; this.k = 3; } }
  function far(o, n) { let s = 0; for (let i = 0; i < n; i++) s += o.m(i) + o.g; return s; }
  const a = [new P(), new Q(), new R()]; let r = [];
  for (let i = 0; i < 600; i++) r[i % 3] = far(a[i % 3], 60);
  A2.prototype.m = function (x) { return x + 2; };
  for (const o of a) r.push(far(o, 60));
  A4.prototype.m = function (x) { return x + 3; }; a[2].m = x => -x;
  for (const o of a) r.push(far(o, 60));
  Object.setPrototypeOf(A1.prototype, { m() { return 7; }, get g() { return 100; } }); delete A4.prototype.m; delete A2.prototype.m; delete a[2].m;
  for (const o of a) r.push(far(o, 60));
  note("far", r); }
// stores to a field at different places in two shapes that take turns
{ class S1 { constructor() { this.a = 0; this.v = 0; } set(v) { this.v = v; return this; } } class S2 extends S1 { constructor() { super(); this.w = 1; } }
  const x = new S1(), y = new S2(); let t = 0; for (let i = 0; i < 9000; i++) t += (i & 1 ? x : y).set(i).v; note("turns", t, x.v, y.v, y.w); }
// a variable that holds a function and gets another one
{ const mk = () => { let f = x => x + 1; return { run(n) { let s = 0; for (let i = 0; i < n; i++) s = f(s) | 0; return s; }, put(g) { f = g; } }; }; const o = mk(), p = mk();
  let s = 0; for (let i = 0; i < 300; i++) s += o.run(50); o.put(x => x + 2); s += o.run(50); p.put(Math.sqrt); s += p.run(50); o.put(p.run); try { o.run(3); } catch (e) { s += e.constructor.name; }
  for (let i = 0; i < 300; i++) s = String(s).length + p.run(9); note("held", s); }
// parseInt of doubles, indexOf of a text and shift
{ const ds = [0.5, -0.5, -0, 1e-6, 1e-7, 123456789012, 1.5e300, 1e21, 999999999999999868928, -7.9, NaN, Infinity, 3.999], ws = ["ab", "c", "\u0416x", "abc", "x" + "y".repeat(40), 5, null, "ax", ""];
  const g = "ab".repeat(1); let r = []; function pi(d) { return parseInt(d); } function io(a, k) { return a.indexOf(k); } function sh(a) { const x = a.shift(); return x; }
  for (let i = 0; i < 4000; i++) { pi(ds[i % 13] * 1); io(ws, ws[i % 9]); const a = [1, "b", {}]; sh(a); sh(a); if (sh(a) === undefined || a.length) r.push("bad"); }
  for (const d of ds) { const v = pi(d); r.push(Object.is(v, -0) ? "-0" : v); } for (const k of ws) r.push(io(ws, k)); r.push(io(ws, "zz"), io(ws, "x" + g.slice(0, 0) + "y".repeat(40)), io(["a", , "b"], "b"));
  const fz = Object.freeze([1, 2]); try { sh(fz); } catch (e) { r.push(e.constructor.name); } r.push(sh([]), sh([, 1])); note("small", r.join()); }
// bigints that fit a value, and those that do not, against small ones and ints
{ const bs = [0n, 1n, -1n, 10n, 7n, -7n, 140737488355327n, -140737488355328n, 140737488355328n, -140737488355329n, 1n << 64n, -(1n << 64n), (1n << 127n) - 1n, 123456789012345678901234567890n, -98765432109876543210n], is = [0, -1, 1, 2147483647, -2147483648];
  function bin(a, b) { return [a + b, a - b, a * b, a < b, a <= b, a > b, a >= b, a === b, a == b]; } function dm(a, b) { return [a / b, a % b]; } function cmp(a, b) { return [a < b, a <= b, a > b, a >= b, a == b, b < a, b >= a, !(a < b)]; }
  let r = []; for (let k = 0; k < 120; k++) { r = []; for (const a of bs) { for (const b of bs) { r.push(bin(a, b).join()); if (b) r.push(dm(a, b).join()); } for (const i of is) r.push(cmp(a, i).join()); } }
  let h = 0; for (const c of r.join(";")) h = (h * 31 + c.charCodeAt(0)) | 0; note("big", r.length, h, r[40], r[90]); try { dm(5n, 0n); } catch (e) { note(e.message); } }
// chains of string additions
{ function j1(a) { return "x" + a + "y"; } function j2(a, b) { return a + "-" + b + "-" + a + "|" + b; } function j3(a, b) { return a + ("<" + b + ">"); } function j4(a, b) { let t = "p" + a; return t + b + t; } function j5(a, b, c) { return a + b + "s" + c; }
  function j6(a, f) { return "q" + a + f() + "r"; } const long = "lllllllll".repeat(60), wide = "\u4e00\u4e01", vs = [1, -2.5, 1e21, NaN, "s", "", wide, long, null, undefined, true, 12345678901n, "ab".concat(long, "z")];
  for (const q of [vs.slice(0, 4), vs]) for (let k = 0; k < 300; k++) for (const a of q) { const r = [j1(a), j2(a, "w"), j2("w", a), j3(a, 7), j3(7, a), j4(a, a), j5(1, 2, a), j6(a, () => k & 1)]; if (k == 299) note(r.map(x => x.length > 60 ? x.length + x.slice(-9) : x).join()); }
  let n = 0; for (const o of [{ toString() { return "O" + n++; } }, Symbol("z"), { valueOf() { throw new Error("no") } }]) for (const f of [j1, j3, j4, x => j2(x, 3), x => j2("a", x)]) try { note(f(o)); } catch (e) { note(e.message, e.stack); } }
// patterns made again from the same text
{ let r = []; for (let k = 0; k < 200; k++) { r = []; for (const [p, f] of [["a+b", "g"], ["a+b", undefined], ["a+b", "y"], ["a+b", "gi"], ["(?<n>\\d+)-\\k<n>"], ["\u4e00.", "u"], ["", "s"]]) { const x = new RegExp(p, f); x.own = k; r.push(x.source, x.flags, x.exec("xAABaab 12-12 \u4e00b"), x.lastIndex); }
  for (const bad of [["(", "g"], ["a", "gg"], ["a", "uv"]]) try { new RegExp(...bad); } catch (e) { r.push(e.message); } const c = new RegExp("a+b", "g"); c.compile("q", "i"); r.push(String(c), String(new RegExp("a+b", "g"))); } note(r.join("|")); }
// for-in while the object changes, and bigint constants
{ function keys(o, f) { const r = []; for (const k in o) { r.push(k); if (f) f(o, k); } return r.join(); } function bc(n) { return [n === 10n, n % 10n === 0n, n < 0n, -5n * n, n * -2147483648n, 2147483647n + n, typeof 3n, n ? 1n : 0n].join(); }
  let r = []; for (let k = 0; k < 300; k++) r = [keys({ a: 1, b: 2, c: 3 }), keys({ a: 1, 5: 2, c: 3 }), keys({ a: 1, b: 2, c: 3 }, (o, k) => { if (k == "a") delete o.b; }), keys({ a: 1, b: 2 }, (o, k) => { o["n" + k] = 1; }), keys(Object.create({ p: 1, a: 2 }, { a: { value: 1 }, z: { value: 2, enumerable: true } })), keys([4, 5]), keys("ab"), keys(null), keys({ [Symbol()]: 1 }), bc(BigInt(k)), bc(-(1n << 80n))];
  note(r.join("|")); }
// for-in without a frame, left early and run to the end
{ const f = (i, o) => { let n = 0; try { } finally { for (const p in o) { try { n++; } finally { break; } } } return i + n; }, g = o => { let c = 0; for (const p in o) c += p.length; return c; };
  let s = 0; for (let i = 0; i < 2500; i++) s += f(i, { a: 1, b: 2, c: i & 3 }) + g({ a: 1, bb: 2, c: i & 3 }) + g({ bb: 1, 7: 2 }) + g([]); note("forin", s); }
// stores where the old value has its last count there, where old and new are the same, and of values with and without a count
{ class Box { constructor(v) { this.v = v; this.w = null; } } function put(o, x) { o.v = x; } function same(o) { o.v = o.v; } function swap(o) { const t = o.v; o.v = o.w; o.w = t; } function el(a, i, x) { a[i] = x; }
  const olds = []; for (let i = 0; i < 64; i++) olds.push(new Box({ n: i })); const shared = { n: -1 }, vals = i => i % 7 == 0 ? shared : i % 7 == 1 ? "s" + i : i % 7 == 2 ? null : i % 7 == 3 ? i : i % 7 == 4 ? { n: i } : i % 7 == 5 ? "lit" : i + 0.5;
  const arr = []; for (let i = 0; i < 64; i++) arr.push({ n: i }); let h = 0; const keep = [];
  for (let i = 0; i < 60000; i++) { const o = olds[i * 7 & 63]; put(o, vals(i)); same(o); if (i % 3 == 0) swap(o); if (i % 1000 == 0) keep.push(o.v); el(arr, i & 63, vals(i + 3)); el(arr, i & 63, arr[i & 63]); const q = arr[i * 5 & 63], v = o.w; h = (h * 31 + String(v !== null && typeof v == "object" ? v.n : v).length + String(q !== null && typeof q == "object" ? q.n : q).length) | 0; }
  note("stores", h, keep.map(v => v && typeof v == "object" ? "o" + v.n : String(v)).join()); }
// rest parameters of functions that hold variables, with more, fewer and no arguments, and with a second function object of the same code
{ const mk = (o, by) => { let n = 0; return { sum(...a) { let s = by; for (let i = 0; i < a.length; i++) s += a[i]; n++; return s + n; }, tail(x, y, ...a) { return x + "/" + y + "/" + a.join() + by; }, all() { let s = by; for (let i = 0; i < arguments.length; i++) s += arguments[i]; return s; },
    pass(...a) { return o.f(by, ...a); }, wrap(...a) { return o.f.apply(o, a); } }; };
  const o = { f(...a) { return a.length + ":" + a; } }, a = mk(o, 1), r = []; let s = 0;
  for (let i = 0; i < 4000; i++) { s += a.sum(1, 2, i) + a.sum() + a.sum(i) + a.all(i, 1) + a.all(); s += a.tail(1).length + a.tail(1, 2, 3, i).length + a.pass(i, 2).length + a.wrap(i, "x").length; }
  const b = mk({ f: Math.max }, 10); r.push(s, b.sum(1, 2, 3), b.all(4, 5), b.tail(), b.pass(3, 40), b.wrap(7, 8), a.pass(), a.wrap()); note("rest", r.join("|")); }
// patterns with and without a place to go on from, on texts of both widths, with groups that take no part
{ const ps = [/(a)|(b)/, /(a)|(b)/g, /(a)|(b)/y, /^x(\d+)?/, /(?:(q)|\w)+$/, /\s*/y, /(?<n>b)/, /b/d, /\d{2,}/g], ts = ["xxab", "bbaq", "x12 34", "", "\u4e00ab", "zz", "  a", 12345, null]; let r = [], h = 0;
  for (let k = 0; k < 400; k++) { r = []; for (const p of ps) for (const t of ts) { if (k % 5 == 0) p.lastIndex = k % 4; const i = p.lastIndex, m = p.exec(t), l = p.lastIndex, q = p.test(t); r.push(i + "," + (m && m.index + ":" + m.join("^") + ":" + m.length + (m.groups ? m.groups.n : "") + (m.indices || "") + m.input) + "," + l + "," + q + "," + p.lastIndex + RegExp.$1 + RegExp.lastMatch); } for (const c of r.join()) h = (h * 31 + c.charCodeAt(0)) | 0; }
  const p = /k(.)/y; p.exec = function () { return null; }; r.push(p.test("kk")); note("re", h, r.join(";")); }
// trees of objects, arrays and strings let go at once: deep, wide, shared below, with holes, accessors and other kinds of objects in them
{ const kinds = [i => ({ n: i, s: "t" + i }), i => [i, "e" + i, [i], , {}], i => new Map([[i, { i }]]), i => () => i, i => ({ get g() { return i; }, x: ["y" + i] }), i => "\u4e00" + i, i => BigInt(i) << 70n, i => ("r" + i).repeat(40) + i, i => /z/g, i => new Float64Array(3)], shared = []; let h = 0;
  const tree = (d, i) => d == 0 ? kinds[i % 10](i) : i & 1 ? { l: tree(d - 1, i * 3 + 1), r: tree(d - 1, i * 5 + 2), k: shared[i % 7] } : [tree(d - 1, i + 1), i, tree(d - 1, i * 7), shared[i % 5]];
  for (let i = 0; i < 9; i++) shared.push(kinds[i](i)); let live = null; for (let i = 0; i < 700; i++) { const t = tree(i % 7, i); if (i % 90 == 0) live = t; let l = { e: null }; for (let j = 0; j < 40; j++) l = j & 1 ? [l, "n" + j] : { l, s: "m" + j }; h = (h + String(JSON.stringify(shared[1])).length) | 0; }
  let c = 0; const walk = v => { c++; if (Array.isArray(v)) v.forEach(walk); else if (v && typeof v == "object" && !(v instanceof Map)) for (const k in v) walk(v[k]); }; walk(live); note("trees", h, c, shared.length, [...shared[2].values()][0].i, shared[3](), shared[4].g); }
// dates as text
{ const r = []; for (const t of [0, -1, 1e12, 1735689599999, -62198755200000, 253402300800000, 8.64e15, -8.64e15, 951782400000]) { const d = new Date(t); r.push(d.toISOString(), d.toUTCString(), JSON.stringify(d)); } note(r.join("|")); }
// equal and unequal texts of every length, against constants and each other: names, parts of other strings, ropes, wide ones, other kinds of values
{ const c = x => (x === "" ? 1 : 0) + (x === "a" ? 2 : 0) + (x === "ab" ? 4 : 0) + (x === "abc" ? 8 : 0) + (x === "abcd" ? 16 : 0) + (x === "abcde" ? 32 : 0) + (x === "abcdefg" ? 64 : 0) + (x === "abcdefgh" ? 128 : 0) + (x === "abcdefghi" ? 256 : 0) + (x === "\u4e00b" ? 512 : 0) + ("abc" !== x ? 1024 : 0),
    sw = x => { switch (x) { case "while": return 1; case "white": return 2; case "return": return 3; case "+": return 4; case "=>": return 5; case "\u4e00\u4e01": return 6; default: return 0; } };
  const base = "abcdefghij", w = "\u4e00bc" + base, vals = [null, undefined, 1, 1.5, true, {}, Symbol.iterator, 5n, "abX", "abcX", "Xbcd", "abcdX", "abcdeXg", "abcdefgX", "abcdefghX", "while", "whitE", "white", "return", "+", "=>", "=", "\u4e00\u4e01", "\u4e00b"];
  for (let i = 0; i <= 9; i++) vals.push(base.slice(0, i), w.slice(3, 3 + i), base.slice(0, i - 1) + base[i - 1], [...base.slice(0, i)].join("")); for (const x of ["while", "return"]) vals.push((" " + x + " ").trim(), x.slice(0, 2) + x.slice(2));
  let h = 0; for (let k = 0; k < 300; k++) for (const v of vals) h = (h * 31 + c(v) + sw(v)) | 0; let e = ""; for (const a of vals) { for (const b of vals) h = (h * 7 + (a === b ? 1 : 0) + (a !== b ? 0 : 2) + (a == b ? 4 : 0)) | 0; e += c(a) + ","; } note("texts", h, e); }
// the order of texts, and of values that become numbers
{ const t = ["", "a", "b", "ab", "aa", "Z", "\u4e00", "\u4e00a", "\xff", "10", "9", "a\0", "abcdefghijk".slice(2, 5), "x".repeat(300) + "y", 9, 10, NaN, null, undefined, true, 10n, { valueOf() { return 5; } }, { toString() { return "aa"; } }, [9]]; let h = 0;
  const lt = (a, b) => (a < b ? 1 : 0) + (a <= b ? 2 : 0) + (a > b ? 4 : 0) + (a >= b ? 8 : 0) + (!(a < b) ? 16 : 0) + (!(a >= b) ? 32 : 0) + (a == b ? 64 : 0) + (a != b ? 128 : 0); let r = "";
  for (let k = 0; k < 60; k++) for (const a of t) for (const b of t) h = (h * 31 + lt(a, b)) | 0; for (const a of t) for (const b of t) r += lt(a, b).toString(36); note("order", h, r); }
// indexOf and includes of every kind of value
{ const o = {}, s = Symbol(), n = "q" + 1, a = [1, 2.5, "x", "q1", o, null, undefined, true, s, NaN, -0, "\u4e00", 7n, "x".repeat(20) + "y", 3], q = [1, 1.0, 2.5, "x", n, o, {}, null, undefined, true, false, s, NaN, 0, -0, "\u4e00", 7n, 8n, "x".repeat(20) + "y", 3, "3", 99], sparse = [, 1], ints = [5, 6, 0], dbl = [0.5, 6, -0];
  let r; for (let k = 0; k < 900; k++) r = q.map(v => a.indexOf(v) + ":" + a.includes(v) + ":" + sparse.indexOf(v) + sparse.includes(v) + ints.indexOf(v) + dbl.indexOf(v) + dbl.includes(v)); let c = 0; for (let i = 0; i < 4000; i++) { c += a.indexOf(q[i % 22]) + (a.includes(q[i % 22]) ? 100 : 0); } note("find", c, r.join()); }
// exports of a bundled module: getters on the object itself, one of them made anew later, one taken away
{ let cfg = { on: 1, keys: ["p", "q"] }, calls = 0; const ex = {}; const def = (o, d) => { for (const k in d) Object.defineProperty(o, k, { enumerable: true, configurable: true, get: d[k] }); };
  def(ex, { config: () => cfg, flag: () => f, n: () => { calls++; return calls & 1; } }); const ex2 = {}; def(ex2, { config: () => ex.config, flag: () => ex.flag, n: () => ex.n });
  function f(x) { return x + ex2.config.on; } const use = i => (0, ex2.flag)(i) + ex2.config.keys.indexOf("q") + ex.n + ex2.n; const read = m => m.config.on; let s = 0;
  for (let i = 0; i < 5000; i++) { s += use(i) + read(ex) + (i % 50 == 0 ? read(ex2) : 0); if (i == 3000) cfg = { on: 3, keys: ["q"] }; if (i == 3500) Object.defineProperty(ex, "config", { configurable: true, value: { on: 7, keys: [] } }); if (i == 4000) Object.defineProperty(ex2, "config", { configurable: true, get: () => ({ on: 9, keys: ["", "", "q"] }) }); }
  delete ex.config; Object.setPrototypeOf(ex, { config: { on: 11 } }); s += read(ex); s += read({ get config() { return { on: 100 }; } }); note("exports", s, calls); }
// one getter reached from objects of many shapes, then from one that hides it, then another getter
{ class A { constructor(k, i) { this.k = k; if (i & 1) this.a = 1; if (i & 2) this.b = 2; if (i & 4) this.c = 3; if (i & 8) this.d = 4; } get isS() { return this.k == 3; } get v() { return this.k * 2; } }
  const xs = []; for (let i = 0; i < 16; i++) xs.push(new A(i % 5, i)); const g = o => o.isS ? 1 : 2, v = o => o.v, w = (o, i) => { o.k = i; return o.isS; }; let s = 0;
  for (const m of [2, 9, 16]) for (let i = 0; i < 4000; i++) { const o = xs[i % m]; s += g(o) + v(o) + (w(o, i % 5) ? 10 : 0); }
  const h = new A(3, 0); Object.defineProperty(h, "isS", { value: false }); s += g(h) * 1000; Object.defineProperty(A.prototype, "isS", { get() { return true; } }); for (let i = 0; i < 100; i++) s += g(xs[i % 16]); s += v("str") === undefined ? 5 : 0; note("getters", s); }
// stores to objects of a second shape after the first, to frozen ones, through setters, and behind another store
{ class P { constructor(x) { this.p = 0; this.q = 0; this.t = null; if (x) this.x = x; } } const st = (o, i) => { o.p = o.q; o.q = i; o.t = o; return o.p; }, inc = o => { o.p++; o.q += 2; return o.p + o.q; }; const a = new P(0), b = new P(1); let s = 0, set = 0;
  for (let i = 0; i < 3000; i++) s += st(a, i) + inc(a); for (let i = 0; i < 3000; i++) s += st(i & 1 ? a : b, i) + inc(b); const z = Object.freeze(new P(2)), u = { q: 1, set p(v) { set += v; }, get p() { return 4; } }; let err = 0;
  for (let i = 0; i < 300; i++) { try { s += st(z, i); } catch (e) { err++; } s += st(u, i) + inc(u); s += st({ q: i }, i) + st({ z: 1, q: 2 }, i); try { st(i & 1 ? null : 5, 1); } catch (e) { err++; } } st(a, 1); note("puts", s, set, z.p, a.t === a, Object.keys(b).join()); }
// a field read from texts and numbers as well as objects of many shapes
{ const t = d => typeof d === "string" ? "s" : d.type, ty = d => d.type, r = [], ds = ["str", "", 5, true, { type: "a" }, { type: "b", x: 1 }, { x: 1, type: "c" }, { y: 1, type: "d" }, { z: 1, type: "e" }, { type: "f", q: 1 }, { nt: 1 }, [1], () => 1]; let h = 0;
  for (let i = 0; i < 9000; i++) { const x = ty(ds[i % (i < 3000 ? 2 : 13)]); h = (h * 31 + (x === undefined ? 7 : x.charCodeAt(0)) + String(t(ds[i % 13])).length) | 0; } String.prototype.type = "S"; for (const d of ds) r.push(ty(d)); delete String.prototype.type; for (const d of ds) r.push(ty(d)); try { ty(null); } catch (e) { r.push(e instanceof TypeError); } note("fields", h, r.join()); }
// every case above has run: the results, and a last line that shows it
note("end of the cases");
(typeof console === "undefined" ? print : console.log)(out.join("\n"));
