var TRAIN = false;
var hook = null;
const half = [0.5];
function gets(m, n) { let s = 0; for (let j = 0; j < n; j++) { const v = m.get(j & 31); if (v !== undefined) s = (s + v) | 0; if (hook !== null && j === 500) hook(); } return s; }
function has(m, n) { let s = 0; for (let j = 0; j < n; j++) { if (m.has(j & 31)) s++; if (hook !== null && j === 500) hook(); } return s; }
function hasSet(m, n) { let s = 0; for (let j = 0; j < n; j++) if (m.has(j & 31)) s++; return s; }
function any(m, k) { return m.get(k); }
function anyHas(m, k) { return m.has(k); }
const m = new Map(), st = new Set(), objs = [{}, [], () => 1, Symbol("s")], out = [];
for (let i = 0; i < 40; i += 3) { m.set(i, i * 2); st.add(i); }
m.set("str", "text").set(1.5, { deep: 1 }).set(NaN, "nan").set(10n, "big").set(true, "yes").set(null, "null").set(undefined, "undef");
for (const o of objs) m.set(o, typeof o);
const keys = [3, 4, (3 + half[0]) - half[0], "str", "st" + "r", "no", 1.5, NaN, 0 / 0, 10n, 11n, true, false, null, undefined, -0, 0, objs[0], objs[1], objs[2], objs[3], {}];
function text(v) { return typeof v === "object" && v !== null ? JSON.stringify(v) : String(v); }
for (let k = 0; k < 30; k++) out.push(gets(m, 1000), has(m, 1000), hasSet(st, 1000));
for (let k = 0; k < 20; k++) for (const key of keys) { const v = any(m, key), h = anyHas(m, key); if (k === 19) out.push(text(v), h); }
// a string built from parts, and values that only the map holds
for (let k = 0; k < 300; k++) { let s = "a"; for (let i = 0; i < 40; i++) s += "part" + i; m.set(s + k, { v: [k] }); const v = any(m, s + k); m.delete(s + k); out.push(k % 50 ? "" : v.v[0]); }
if (!TRAIN) {
  const tries = (f) => { try { return text(f()); } catch (e) { return e.name + ": " + e.message; } };
  const get = Map.prototype.get, mhas = Map.prototype.has;
  // other receivers with the same method, or with one of their own
  out.push(tries(() => any(new WeakMap([[objs[0], 5]]), objs[0])), tries(() => any({ get: get }, 1)), tries(() => any({ get(k) { return "own" + k; } }, 1)));
  out.push(tries(() => any(Object.create(m), 3)), tries(() => any(new URLLike(), 3)), tries(() => anyHas(st, 3)), tries(() => anyHas({ has: mhas }, 3)));
  out.push(tries(() => anyHas(new WeakSet([objs[1]]), objs[1])), tries(() => anyHas({ has: Set.prototype.has, __proto__: m }, 3)));
  const sub = new (class extends Map { get(k) { return super.get(k) === undefined ? "none" : "sub" + super.get(k); } })([[3, 1]]);
  out.push(any(sub, 3), any(sub, 4));
  // the method is replaced between two calls and in the middle of a loop, then put back
  Map.prototype.get = function (k) { return 1; }; out.push(gets(m, 1000)); Map.prototype.get = get; out.push(gets(m, 1000));
  hook = function () { Map.prototype.get = function (k) { return k; }; Map.prototype.has = function () { return false; }; };
  out.push(gets(m, 1000), has(m, 1000)); hook = null; Map.prototype.get = get; Map.prototype.has = mhas;
  // the map changes inside the loop
  hook = function () { m.clear(); }; out.push(gets(m, 1000)); hook = function () { m.set(4, 100); }; out.push(gets(m, 1000), has(m, 1000));
}
function URLLike() { this.get = Map.prototype.has; }
globalThis.result = out.join(" ");
