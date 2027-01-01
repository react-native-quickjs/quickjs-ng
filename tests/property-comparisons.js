/* Properties compared with each other, and loops that walk lists, with every kind of value. */
import { assert } from "./assert.js";
function P(car, cdr) { this.car = car; this.cdr = cdr; }
function len(l) { let n = 0; while (l !== null) { n++; l = l.cdr; } return n; }
function lenu(l) { let n = 0; for (; l; l = l.cdr) n++; return n; }
function same(a, b) { while (true) { if (a === null) return b === null; if (b === null) return false; if (a.car !== b.car) return false; a = a.cdr; b = b.cdr; } }
function eqs(a, b) { return a.car === b.car; }
function nes(a, b) { return a.car !== b.car; }
function br(a, b) { if (a.car === b.car) return 1; return 2; }
function last(l, sum) { let p = null; while (l !== null) { p = l; sum += p.car === p.cdr ? 1 : 2; l = l.cdr; } return [p, sum]; }
function pick(l, k) { let r = undefined; while (l) { r = l.cdr; if (r === k) return r; l = r; } return r; }
function sumv(l) { let v = false, s = 0; for (let n = l; n !== null; n = n.cdr) { if (v === n.car) s++; v = n.car; if (!v) s += 10; } return [s, v]; }
const o1 = {}, o2 = {}, long = 'x'.repeat(40);
const mk = () => [0, 1, -1, 2, 1073741823, -1073741824, 'a', 'b', ('a' + long).slice(0, 1), 'ab', 'a' + 'b'.charAt(0), long + 'y1', long + 'y2', long + 'y1', '', true, false, null, undefined, o1, o2, 'ä', 'ä' + '', '\u1E9Cand', '\u1E9C' + 'and', '\u1E9Cor', 'a' + long + long, 'a' + long + long];
const A = mk(), B = mk(), want = A.map(a => B.map(b => Object.is(a, b) || a === b));
let bad = 0, checks = 0;
const PA = A.map(a => new P(a, null)), PB = B.map(b => new P(b, null));
for (let r = 0; r < 80; r++) {
  for (let i = 0; i < A.length; i++) for (let j = 0; j < B.length; j++) {
    const w = want[i][j]; checks += 3;
    if (eqs(PA[i], PB[j]) !== w) bad++;
    if (nes(PA[i], PB[j]) === w) bad++;
    if (br(PA[i], PB[j]) !== (w ? 1 : 2)) bad++;
  }
  for (let n = 0; n < 12; n++) {
    let l = null, m = null; for (let i = 0; i < n; i++) { l = new P(A[(i * 7 + r) % A.length], l); m = new P(B[(i * 7 + r) % B.length], m); }
    checks += 6;
    if (len(l) !== n) bad++; if (lenu(l) !== n) bad++; if (!same(l, m)) bad++; if (same(l, new P(1, m))) bad++;
    const x = last(l, 0); if (n ? x[0].cdr !== null : x[0] !== null) bad++;
    const k = pick(l, null); if (n ? k !== null : k !== undefined) bad++;
    const q = sumv(l); let s = 0, v = false; for (let i = n - 1; i >= 0; i--) { const c = A[(i * 7 + r) % A.length]; if (v === c) s++; v = c; if (!v) s += 10; } checks++; if (q[0] !== s || q[1] !== v) bad++;
  }
}
/* objects of the same class that hold decimals from now on */
for (let r = 0; r < 600; r++) { checks += 2; if (eqs(new P(0.5, null), new P(0.5, null)) !== true) bad++; if (eqs(new P(NaN, null), new P(NaN, null)) !== false) bad++; }
for (let r = 0; r < 80; r++) for (let n = 0; n < 5; n++) { let l = null; for (let i = 0; i < n; i++) l = new P(i / 2, l); checks += 2; if (len(l) !== n || !same(l, l)) bad++; if (sumv(l)[0] !== (n > 0 ? 10 : 0)) bad++; }
assert(bad, 0);
