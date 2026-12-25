var TRAIN = true; 
const out = [];
const R = (function () {   // the captured variables of functions that are reached through a global object
  let seed = 49734321, calls = 0, last = null, hook = null;
  Math.random = function () { calls++; seed = (seed * 1103515245 + 12345) & 0x7fffffff; if (hook !== null) return hook(seed); return seed / 0x7fffffff; };
  Math.keep = function (v) { const old = last; last = v; return old; };
  return { set hook(f) { hook = f; }, get calls() { return calls; }, get seed() { return seed; }, get last() { return last; } };
})();
function pick(n, m) { let s = 0; for (let i = 0; i < m; i++) s += Math.floor(Math.random() * n); return s; }
function shuffle(a) { for (let i = a.length; i !== 0;) { const j = Math.floor(Math.random() * i); i--; const t = a[i]; a[i] = a[j]; a[j] = t; } return a; }
function pair(n, m) { let s = 0; for (let i = 0; i < m; i++) s += Math.max(Math.random() * n | 0, Math.random() * n | 0) + Math.sqrt(Math.abs(Math.random() - 1)); return s; }
function raw(m) { let r; for (let i = 0; i < m; i++) r = Math.floor(Math.random()); return r; }
function nest(n, m) { let s = 0; for (let i = 0; i < m; i++) s += Math.floor(Math.floor(Math.random() * n) / 2 + Math.random()); return s; }
function swap(v, m) { let o; for (let i = 0; i < m; i++) o = Math.keep(v); return o; }
let h = 0;
const mix = (v) => { const s = String(v); for (let k = 0; k < s.length; k++) h = (h * 31 + s.charCodeAt(k)) | 0; };
const deck = []; for (let i = 0; i < 52; i++) deck.push('c' + i);
for (let i = 0; i < 3000; i++) { mix(pick(i + 1, 3)); if (i % 20 === 0) mix(shuffle(deck).join()); mix(pair(9, 3)); mix(raw(3)); mix(nest(i, 3)); mix(swap(i & 1 ? i : i + 0.5, 1 + (i & 1))); }
out.push(h, R.calls, R.seed, deck.join());
if (!TRAIN) {
for (const v of ['text' + h, { a: h }, [h], null, undefined, 1.5, true, 10n ** 20n, Symbol('s'), () => 1, R]) { const o = swap(v, 1); out.push('held ' + typeof o + ' ' + (R.last === v)); }
for (let i = 0; i < 300; i++) swap({ i, s: 'object ' + i }, 1);   // the old value is let go
out.push(JSON.stringify(R.last)); { const o = { x: 1 }; swap(o, 1); swap(o, 1); swap(o, 1); out.push(swap(null, 1) === o, o.x); }
const vals = [0.75, '7.9', 'x', null, undefined, true, { valueOf() { out.push('valueOf'); return 3.7; } }, -0.5, -0, NaN, Infinity, 1e300, 5n, Symbol()];
for (const v of vals) { const c0 = R.calls; let r; R.hook = () => v; try { r = raw(1); r = Object.is(r, -0) ? '-0' : String(r); } catch (e) { r = e.name; } out.push('raw ' + r + ' ' + (R.calls - c0)); try { r = String(pick(3, 1)); } catch (e) { r = e.name; } out.push('pick ' + r + ' ' + (R.calls - c0)); }
{ const c0 = R.calls; R.hook = () => { throw new Error('next'); }; try { raw(1); } catch (e) { out.push(e.message, R.calls - c0); } }
const F = Math.floor;
{ let n = 0; R.hook = () => { n++; Math.floor = () => 'other'; return 2.5; }; out.push('replaced ' + raw(1), n); out.push('replaced ' + raw(1), n); Math.floor = F; }
{ R.hook = () => { delete Math.floor; return '4.5'; }; out.push('deleted ' + raw(1)); try { raw(1); } catch (e) { out.push(e.name); } Math.floor = F; }
{ let k = 0; R.hook = () => ++k * 1.5; out.push('nest ' + nest(3, 1), k, 'pair ' + pair(2, 1), k); }
{ const M = Math; R.hook = () => { globalThis.Math = { floor() { return 'new Math'; }, random: M.random }; return 6.5; }; out.push('Math ' + raw(1), 'Math ' + raw(1)); globalThis.Math = M; }
{ let deep = 0; R.hook = () => deep++ < 5 ? raw(1) + 1.5 : 1; out.push('deep ' + raw(1), deep); }
R.hook = null; out.push(pick(100, 1), R.calls, R.seed);
}
globalThis.result = out.join('\n');
