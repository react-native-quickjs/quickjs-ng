// Maps and Sets of every kind of key, growing, shrinking, deleted from while they are walked: against a list of pairs.
const print = globalThis.print ?? console.log;
let seed = 12345; const rnd = n => (seed = (seed * 1103515245 + 12345) & 0x7fffffff) % n;
const objs = Array.from({ length: 400 }, (_, i) => ({ i })), syms = Array.from({ length: 50 }, (_, i) => Symbol("s" + i));
const key = k => { switch (k % 9) { case 0: return k; case 1: return "k" + k; case 2: return objs[k % 400]; case 3: return k + 0.5; case 4: return syms[k % 50]; case 5: return -k; case 6: return BigInt(k); case 7: return "x".repeat(k % 5) + k; default: return [NaN, -0, 0, null, undefined, true, false, "", 1e300, -1e300, 2 ** 31, -(2 ** 31)][k % 12]; } };
const same = (a, b) => a === b || (a !== a && b !== b);
const m = new Map(), l = []; let bad = 0;
for (let i = 0; i < 6000; i++) {
  const k = key(rnd(700)), at = l.findIndex(e => same(e[0], k)), op = rnd(10);
  if (op < 5) { m.set(k, i); if (at < 0) l.push([Object.is(k, -0) ? 0 : k, i]); else l[at][1] = i; }
  else if (op < 8) { if (m.delete(k) !== (at >= 0)) bad++; if (at >= 0) l.splice(at, 1); }
  else { if (m.get(k) !== (at < 0 ? undefined : l[at][1]) || m.has(k) !== at >= 0) bad++; }
  if (i % 1500 === 1499) { let n = 0; for (const [a, b] of m) { if (!same(a, l[n][0]) || b !== l[n][1]) bad++; n++; } print(i, m.size, l.length, n, bad); if (i === 2999) { m.clear(); l.length = 0; } }
}
const big = new Map(); let sum = 0;
for (let i = 0; i < 50000; i++) big.set(i * 7, i);
for (let r = 0; r < 4; r++) for (let i = 0; i < 50000; i++) sum += big.get(i * 7) + (big.has(i * 7 + 1) ? 1e9 : 0);
for (let i = 0; i < 50000; i += 2) big.delete(i * 7);
for (let i = 0; i < 50000; i++) sum += big.get(i * 7) ?? 1;
print(sum, big.size, big.get(7.0), big.get("7"), new Map([[1, "a"]]).get(1.0), new Map([[2n, "b"]]).get(2n), new Map([[2n, "b"]]).get(2));
const w = new Set([1, 2, 3, 4]); const seen = [];
for (const v of w) { seen.push(v); if (v === 2) { w.delete(1); w.delete(2); w.delete(3); w.add(2); w.add(9); } if (seen.length > 20) break; }
print(seen.join(), [...w].join());
for (let i = 0, q = new Set(); i < 20000; i++) { q.add(i); if (i >= 5) q.delete(i - 5); if (i === 19999) print(q.size, [...q].join()); }
let wm = new WeakMap(), ws = new WeakSet(), live = [];
for (let i = 0; i < 5000; i++) { const o = { i }; wm.set(o, i); ws.add(o); if (i % 10 === 0) live.push(o); if (i % 7 === 0) wm.delete(o); }
print(live.filter(o => wm.get(o) === (o.i % 7 === 0 ? undefined : o.i) && ws.has(o)).length, wm.has({}));
const g = Map.groupBy([1, 2, 3, 4, 5], x => x % 2); print([...g].map(([a, b]) => a + ":" + b).join(" "), new Set([1, 2, 3]).union(new Set([3, 4])).size, [...new Set([1, 2, 3]).intersection(new Set([3, 2]))].join());
