// an old-style class whose methods run only from the loops of `run`
function Entry(key, hash, next) { this.key = key; this.hash = hash; this.next = next; this.value = null; }
Entry.prototype = { matches: function (key, hash) { return this.hash === hash && this.key === key; }, get twice() { return this.value; } };
function Table() { this.count = 0; this.slots = this.allocate(16); this.limit = 12; }
Table.prototype = {
  allocate: function (n) { const a = []; for (let i = 0; i < n; i++) a.push(null); return a; },
  slotOf: function (hash) { return hash & (this.slots.length - 1); },
  hashOf: function (key) { return key * 7 + 3; },
  find: function (key, hash, slot) {
    let e = this.slots[slot];
    while (e !== null && !e.matches(key, hash)) e = e.next;
    return e;
  },
  get: function (key) { const h = this.hashOf(key), e = this.find(key, h, this.slotOf(h)); return e === null ? null : e.value; },
  put: function (key, value) {
    const h = this.hashOf(key), slot = this.slotOf(h);
    let e = this.find(key, h, slot);
    if (e === null) {
      e = this.slots[slot] = new Entry(key, h, this.slots[slot]);
      if (++this.count > this.limit) this.grow();
    }
    const old = e.value;
    e.value = value;
    return old;
  },
  grow: function () {
    const slots = this.allocate(this.slots.length * 2);
    for (let i = 0; i < this.slots.length; i++) {
      let e = this.slots[i];
      while (e !== null) { const next = e.next, k = e.hash & (slots.length - 1); e.next = slots[k]; slots[k] = e; e = next; }
    }
    this.slots = slots;
    this.limit = slots.length * 3 / 4;
  }
};
function run(n) {
  const t = new Table();
  let s = 0;
  for (let i = 0; i < n; i++) t.put(i, i * 3);
  for (let k = 0; k < 5; k++) for (let i = 0; i < n; i++) s = (s + t.get(i)) | 0;
  return s;
}
class Point {
  constructor(x, y) { this.x = x; this.y = y; }
  get sum() { return this.x; }
  plus(o) { return new Point(this.x + o.x, this.y + o.y); }
}
function walk(n) { let p = new Point(0, 1), s = 0; const d = new Point(1, 2); for (let i = 0; i < n; i++) { p = p.plus(d); s = (s + p.sum) | 0; } return s + p.y; }
const out = [];
for (let k = 0; k < 20; k++) out.push(run(3000) + ":" + walk(3000));
// a class that no compiled function met before, and one that is never used
class Late extends Point { constructor(k) { super(k, k); this.late = true; } get sum() { return -this.x; } }
class Never { constructor() { this.a = 1; } get b() { return this.a; } }
const late = new Late(3);
out.push(late.sum, late.plus(late).x, Object.keys(late).join(), Never.name, typeof Never.prototype.b, Never.toString().length);
globalThis.result = out.join(" ");
