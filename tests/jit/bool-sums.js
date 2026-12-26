// sums, differences and products of booleans, null, undefined and numbers; values compared with themselves; characters read in loops from strings of every kind
const out = []; function note(s) { if (s !== out[out.length - 1]) out.push(s); }
function count(a, f) { let n = 0; for (let i = 0; i < a.length; i++) n += f(a[i]); return n; }
function less(a, f) { let n = 10; for (const x of a) n -= f(x); return n; }
function times(a, f) { let n = 1; for (const x of a) n *= f(x); return n; }
const F = [(x) => x > 2, (x) => x === 3, (x) => (x > 2 ? true : null), (x) => (x > 2 ? undefined : true), (x) => (x > 2 ? 0.5 : false), (x) => (x > 2 ? "s" : true), (x) => x > 0, (x) => -(x > 2), (x) => (x > 2 ? -0 : false)];
const show = (v) => Object.is(v, -0) ? "-0" : typeof v + v;
for (const set of [[F[0]], F.slice(0, 3), F.slice(0, 5), F]) for (let n = 0; n < 300; n++) note(set.map((f) => [count([1, 2, 3, 4], f), less([1, 2, 3, 4], f), times([1, 2, 3, 4], f), times([3, 4], f)].map(show).join()).join(";"));
function big(b) { let n = 2147483645; for (let i = 0; i < 5; i++) n += b; return n; }
for (let n = 0; n < 300; n++) note([big(true), big(false), big(null), big(n > 200 ? undefined : true)].map(show).join());
function self(x) { return [x == x, x === x, x != x, x !== x, x <= x, x < x].join(); }
for (let n = 0; n < 300; n++) note([1, NaN, "a", "", {}, null, undefined, true, 1.5, 10n, Symbol.iterator].map((x) => typeof x === "symbol" ? x === x : self(x)).join(";"));
function same(s, i, j) { return s.charAt(i) == s.charAt(j) && s.charCodeAt(i) === s.charCodeAt(j) && s[i] === s[j]; }
function sum(s) { let t = 0; for (let i = 0; i < s.length; i++) t = (t * 31 + s.charCodeAt(i)) | 0; return t; }
function grid(a, s) { let t = 0; for (let k = 0; k < a.length; k++) for (let i = 0; i < s.length; i++) for (let j = 0; j < a[k].length; j++) if (a[k].charCodeAt(j) === s.charCodeAt(i)) t += i * j + 1; return t; }
function grow(s, n) { let t = s, h = 0; for (let i = 0; i < n; i++) { h = (h * 7 + s.charCodeAt(i % s.length)) | 0; t += String.fromCharCode(97 + (h & 15)); if (i % 50 === 0) t.charCodeAt(1); } return h + t.slice(-5) + t.length; }
const long = "abcdefghij".repeat(30), wide = "\u4e2d\u6587abc".repeat(30), rope = ("x" + Math.random()).slice(0, 1) + long + long, part = long.slice(7, 200), wpart = wide.slice(3, 90), S = ["", "a", long, wide, rope, part, wpart, "\xe9\xff"];
for (let n = 0; n < 300; n++) note(S.map((s) => sum(s) + "," + grid(S.slice(0, 3), s.slice(0, 20)) + "," + same(s, 1, 1) + same(s, 1, 2) + (s ? grow(s, 200) : "")).join(";"));
(typeof print === "function" ? print : console.log)(out.join("\n"));
