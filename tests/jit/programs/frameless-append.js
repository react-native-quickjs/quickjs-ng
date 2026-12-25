var TRAIN = false;
class Grid {
  constructor() { this.rows = []; }
  set(i, j, value) { this.rows[i][j] = value; return this; }
  put(i, j, value) { const r = this.rows[i]; r[j] = value; return r.length; }
  mid(i, j, value) { const r = this.rows[i], x = r[0]; r[j] = value; const y = r[j]; r[j + 1] = value; return x + r[0] * 2 + y + r[j + 1] * 3 + r.length; }
}
const out = [];
let h = 0; const mix = (v) => { h = (h * 31 + v) | 0; };
const O = [{ n: 1 }, { n: 2 }, { n: 3 }];
// numbers and objects stored under the next index, in arrays that begin empty and in arrays made with a length
[...Array(400).keys()].forEach((k) => {
  const g = new Grid(), n = 1 + k % 21;
  g.rows.push([], new Array(n), [], new Array(n));
  for (let j = 0; j < n; j++) { g.set(0, j, j + k * 0.5); g.set(1, j, k ^ j); mix(g.put(2, j, O[j % 3])); mix(g.put(3, j, O[(j + k) % 3])); }
  for (let j = 0; j < n; j++) { g.set(0, j, j); mix(g.rows[0][j] + g.rows[1][j] + g.rows[2][j].n * 7 + g.rows[3][j].n); }
  mix(g.rows[0].length); mix(g.rows[1].length);
  for (let j = 0; j < n; j++) { g.rows[0].length = j + 1; mix(g.mid(0, j + 1, j)); }
});
out.push(h);
if (!TRAIN) {
  const show = (a) => { const o = []; for (const k of Reflect.ownKeys(a)) o.push(String(k) + '=' + (typeof a[k] === 'object' && a[k] ? 'o' + a[k].n : String(a[k]))); return o.join(' '); };
  const t = (make, j, v) => {
    for (const m of ['set', 'put', 'mid']) {
      const g = new Grid(), a = make(); g.rows.push(a);
      let r; try { r = g[m](0, j, v); r = r === g ? 'grid' : String(r); } catch (e) { r = e.name; }
      out.push(m + ' ' + String(j) + ' ' + r + ' | ' + show(a) + ' | ' + (j in a));
    }
  };
  const makes = [
    () => [1, 2, 3], () => [], () => new Array(5), () => [1, , 3], () => { const a = [1, 2, 3]; a.length = 6; return a; },
    () => Object.freeze([1, 2]), () => Object.seal([1, 2]), () => Object.preventExtensions([1, 2]),
    () => Object.defineProperty([1, 2], 'length', { writable: false }), () => { const a = [1, 2]; a.extra = 5; return a; },
    () => new Uint8Array(4), () => new Float64Array(3), () => ({ length: 2 }), () => { const a = [1, 2]; Object.setPrototypeOf(a, { set 2(v) { out.push('setter ' + String(v && v.n || v)); } }); return a; },
    () => new Proxy([1, 2], { set(o, k, v) { out.push('trap ' + String(k)); o[k] = v; return true; } }), () => { const a = []; a[70000] = 1; delete a[70000]; a.length = 3; return a; },
    () => { class Sub extends Array {} return Sub.of(1, 2); }, () => (function () { return arguments; })(1, 2),
  ];
  for (const m of makes) for (const j of [0, 1, 2, 3, 5, 9, -1, 1.5, '2', 'x', Symbol.iterator]) for (const v of [7, 1.25, O[1]]) if (!(typeof j === 'symbol' && v !== 7)) t(m, j, v);
  // an accessor on Array.prototype sees the store of a missing element, and none of one that is there
  Object.defineProperty(Array.prototype, 2, { configurable: true, set(v) { out.push('proto ' + String(v.n || v)); }, get() { return 'p'; } });
  for (const m of makes.slice(0, 5)) for (const j of [1, 2, 3]) t(m, j, O[2]);
  delete Array.prototype[2];
  for (const m of makes.slice(0, 5)) for (const j of [1, 2, 3]) t(m, j, O[2]);
  // storage that grows many times, and values that only the array holds
  const g = new Grid(); g.rows.push([], new Array(3000));
  for (let j = 0; j < 3000; j++) { g.set(0, j, { n: j }); g.put(1, j, { n: -j }); }
  g.rows.push([1]); for (let j = 1; j < 3000; j += 2) mix(g.mid(2, j, j)); out.push(h);
  let s = 0; for (let j = 0; j < 3000; j++) s += g.rows[0][j].n * 3 + g.rows[1][j].n;
  out.push(s, g.rows[0].length, g.rows[1].length);
}
globalThis.result = out.join('\n');
