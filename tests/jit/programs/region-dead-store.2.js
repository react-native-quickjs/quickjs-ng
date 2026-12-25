var TRAIN = true; 
const out = [];
const R = (function () {   // a captured number that one call stores several times
  let seed = 49734321, other = 7, text = 'start';
  Math.next = function () {
    seed = ((seed + 0x7ed55d16) + (seed << 12)) & 0xffffffff;
    seed = ((seed ^ 0xc761c23c) ^ (seed >>> 19)) & 0xffffffff;
    seed = ((seed + 0x165667b1) + (seed << 5)) & 0xffffffff;
    seed = ((seed ^ 0xb55a4f09) ^ (seed >>> 16)) & 0xffffffff;
    return (seed >>> 0) / 0x100000000;
  };
  Math.two = function (v) { seed = (seed + v) | 0; other = seed ^ 5; seed = (seed * 3) | 0; other = (other + 1) | 0; return seed; };   // two variables in turn
  Math.look = function (v, f) { seed = (seed + v) | 0; const s = f(); seed = (seed ^ s) | 0; seed = (seed + 1) | 0; return s; };   // another function reads the first store
  Math.cond = function (v) { seed = (seed + v) | 0; if (v & 1) seed = (seed ^ 77) | 0; seed = seed & 0x3fffffff; return seed; };   // a branch between the stores
  Math.thro = function (v, o) { seed = (seed + v) | 0; const k = o.x; seed = (seed + k) | 0; return seed; };   // a read that can run code or throw between
  Math.dbl = function (v) { seed = seed + v * 0.5; seed = seed * 0.25; seed = Math.floor(seed) | 0; return seed; };   // doubles
  Math.txt = function (v) { text = 't' + v; seed = v | 0; seed = (seed + 2) | 0; text = seed; text = (seed + 1) | 0; return text; };   // over a string
  return { get seed() { return seed; }, set seed(v) { seed = v; }, get other() { return other; }, get text() { return text; }, read: () => seed };
})();
let h = 0; const mix = (v) => { const s = String(v); for (let k = 0; k < s.length; k++) h = (h * 31 + s.charCodeAt(k)) | 0; };
const O = { x: 3 };
function next(n) { let s = 0; for (let i = 0; i < n; i++) s += Math.next(); return s; }
function two(n) { let s = 0; for (let i = 0; i < n; i++) s = (s + Math.two(i)) | 0; return s; }
function look(n) { let s = 0; for (let i = 0; i < n; i++) s = (s + Math.look(i, R.read)) | 0; return s; }
function cond(n) { let s = 0; for (let i = 0; i < n; i++) s = (s + Math.cond(i)) | 0; return s; }
function thro(n, o) { let s = 0; for (let i = 0; i < n; i++) s = (s + Math.thro(i, o)) | 0; return s; }
function dbl(n) { let s = 0; for (let i = 0; i < n; i++) s += Math.dbl(i); return s; }
function txt(n) { let s = 0; for (let i = 0; i < n; i++) s += Math.txt(i); return s; }
for (let i = 0; i < 1500; i++) { mix(next(6)); mix(R.seed); mix(two(5)); mix(R.other); mix(look(5)); mix(cond(6)); mix(thro(5, O)); mix(dbl(5)); mix(R.seed); mix(txt(5)); mix(R.text); }
out.push(h, R.seed, R.other, R.text);
if (!TRAIN) {
  for (const v of ['a string', { a: 1 }, 1.5, null, undefined, NaN, 5n]) {   // the first read is no int: the call leaves the compiled code
    for (const f of [next, two, cond, dbl]) { R.seed = v; let r; try { r = String(f(3)); } catch (e) { r = e.name; } out.push(r + ' ' + String(R.seed)); }
  }
  R.seed = 5; { const o = { get x() { return R.seed; } }; out.push(thro(4, o), R.seed); }   // the getter sees the store before it
  { const o = { get x() { throw new Error('at ' + R.seed); } }; try { thro(4, o); } catch (e) { out.push(e.message, R.seed); } }
  { const big = { s: 'x'.repeat(50) }; R.seed = big; out.push(txt(2), R.seed, big.s.length); }   // the value before both stores is let go once
  R.seed = 1; out.push(next(3), R.seed);
}
globalThis.result = out.join('\n');
