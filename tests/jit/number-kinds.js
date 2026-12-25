// Number.isInteger and its like on values of every kind, new Array(n), appending to an array of a class, a getter found by a symbol,
// strings of all three kinds, and generators resumed at many places.
const out = [];
function kinds(v) { return "" + Number.isInteger(v) + Number.isSafeInteger(v) + Number.isNaN(v) + Number.isFinite(v); }
function onNumber(a, b) { const c = a * b; return [isNaN(c), isFinite(c), Number.isNaN(c), Number.isInteger(c), Number.isNaN(c + a)].join(); }
function anyKind(v) { try { return isNaN(v) + "/" + isFinite(v); } catch (e) { return e.name; } }
const vals = [0, -0, 1, -1, 2 ** 31, 2 ** 53, 2 ** 53 - 1, -(2 ** 53 - 1), 1.5, NaN, Infinity, -Infinity, "1", "x", null, undefined, true, {}, [], [7], 5n, Symbol.iterator,
              { valueOf() { out.push("asked"); return 3; } }];
for (let i = 0; i < 6000; i++) kinds(i), onNumber(i, 2), anyKind(i);
for (const v of vals) out.push(kinds(v) + " " + anyKind(v));
for (const v of [0.5, NaN, Infinity, 1e308]) out.push(onNumber(v, 3), onNumber(v, 1e10));

class Row extends Array {
    static get [Symbol.species]() { return this; }
    constructor(n, m) { super(n); for (let i = 0; i < n; i++) this[i] = new Array(m); this.rows = n; }
    same() { return new this.constructor[Symbol.species](this.rows, 2); }
}
function fill(r) { let s = 0; for (let i = 0; i < r.length; i++) for (let j = 0; j < 2; j++) { r[i][j] = i + j; s += r[i][j]; } return s; }
let total = 0;
for (let i = 0; i < 3000; i++) { const r = new Row(1 + i % 5, 2).same(); total += fill(r) + r.length + (r instanceof Row ? 1 : 0); }
out.push(total);
out.push(Object.keys(new Row(3, 1)).join(), new Row(0, 1).length, new Array(70000).length, 3 in new Array(5));
const base = Object.getPrototypeOf(Row.prototype), seen = [];
Object.defineProperty(Row.prototype, 2, { set(v) { seen.push(typeof v); }, get() { return "own"; }, configurable: true });
{ const r = new Row(4, 1); out.push(Object.keys(r).join(), r[2], seen.join()); }
delete Row.prototype[2];
{ const r = new Row(4, 1); out.push(Object.keys(r).join(), seen.join()); }
for (const n of [-1, 1.5, 2 ** 32]) try { new Array(n); } catch (e) { out.push(e.name); }

function* many(n) { let i = 0; while (i < n) { yield i++; yield "a" + i; if (i % 3) yield [i]; yield i * 0.5; const got = yield null; if (got) i += got; } return "end"; }
function drain(n) { let s = 0; const g = many(n); for (let x = g.next(); !x.done; x = g.next(x.value === null ? 1 : 0)) s += String(x.value).length; return s; }
let t2 = 0; for (let i = 0; i < 900; i++) t2 += drain(i % 40);
out.push(t2);

const long = "The quick brown fox jumps over the lazy dog 0123456789 and again the same words come here ".repeat(9);
function words(re, s) { let n = 0, m; re.lastIndex = 0; while ((m = re.exec(s)) !== null) n += m[0].length + m.index % 7 + (m[1] || "").length; return n; }
const pats = [/\w+/g, /(\d)\d*/g, /[aeiou](.)/g, /q.*?k/g, /x|y/g], subj = [long, long.slice(40, 700), long + "\u0444\u0445", long.slice(3, 9)];
let t3 = 0; for (let i = 0; i < 400; i++) t3 += words(pats[i % 5], subj[i % 4]) + (/^(\w+) /.exec(subj[i % 4]) || [""])[0].length + (/^zz/.test(subj[i % 4]) ? 1 : 0);
out.push(t3);
{ const st = /\w+|\s+/y; let n = 0; for (let k = 0; k < 60; k++) { st.lastIndex = 0; let m; while ((m = st.exec(subj[1]))) n += m[0].length; } out.push(n, st.lastIndex); }
console.log(out.join("\n"));
