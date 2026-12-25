class Vec { constructor(x, y, z) { this.x = x; this.y = y; this.z = z; } dot(o) { return this.x * o.x + this.y * o.y + this.z * o.z; } }
class Info {   // more fields than the four a small cell holds
  isHit = false; hitCount = 0; shape = null; position = null; normal = null; color = null; distance = null;
  constructor() { this.color = Info.base; }
}
Info.base = new Vec(9, 9, 9);
class Pair { constructor(a, b) { this.a = a; this.b = b; } }
class Ball {
  constructor(c, r, name) { this.c = c; this.r = r; this.name = name; }
  hit(o, d) {   // the object is made in the frame and moves out when it is returned
    const info = new Info(); info.shape = this;
    const px = o.x - this.c.x, b = px * d.x + (o.y - this.c.y) * d.y, q = this.r * this.r - (px * px - b * b);
    if (q > 0) { info.isHit = true; info.distance = -b - Math.sqrt(q); info.position = new Vec(o.x + d.x * info.distance, o.y + d.y, o.z); info.normal = new Vec(px, b, q); info.color = this.c; }
    return info;
  }
}
class World {
  constructor(shapes) { this.shapes = shapes; this.seen = 0; }
  nearest(o, d, skip) {   // `best` is one of two objects of the loop, or the first
    let best = new Info(), hits = 0; best.distance = 2000;
    for (let i = 0; i < this.shapes.length; i++) { const s = this.shapes[i]; if (s !== skip) { const f = s.hit(o, d); if (f.isHit && f.distance < best.distance) { best = f; hits++; } } }
    best.hitCount = hits; this.seen += hits;
    return best;
  }
  label(i, o) {   // the only owner of a string just made is the moved object
    const info = new Info(); info.shape = 'shape ' + i + ':' + o.x; info.normal = [i, i + 0.5]; info.position = { at: i };
    if (i % 3 === 0) return info;
    return new Pair(info, 'tail ' + i);
  }
  nest(i) { const v = new Vec(i, 'y' + i, i / 2), p = new Pair(v, 'p' + i); if (i & 1) return p; return p.a; }
}
const w = new World([new Ball(new Vec(1, 2, 3), 2.5, 'one'), new Ball(new Vec(4, 0, 1), 3.5, 'two'), new Ball(new Vec(-3, 1, 0), 1.5, 'three')]);
const out = [], ring = new Array(64).fill(null), weak = new WeakMap(), kept = [];
let h = 0, sum = 0;
const add = (v) => { const s = String(v); for (let k = 0; k < s.length; k++) h = (h * 31 + s.charCodeAt(k)) | 0; };
const show = (f) => f === null ? '-' : f instanceof Pair ? 'P(' + show(f.a) + ',' + f.b + ')' : f instanceof Vec ? [f.x, f.y, f.z].join('/') :
  [f.isHit, f.hitCount, f.shape instanceof Ball ? f.shape.name : f.shape, f.position && (f.position.at ?? show(f.position)), f.normal && (f.normal.length ? f.normal.join('+') : show(f.normal)), show(f.color), f.distance].join(' ');
const N = 60000;
for (let i = 0; i < N; i++) {
  const o = new Vec((i % 11) - 5, (i % 7) / 3, i % 5), d = new Vec(0.6, 0.8, 0);
  const best = w.nearest(o, d, w.shapes[i % 4]);
  sum += best.distance + best.hitCount;
  const j = i & 63, old = ring[j];
  if (old !== null && (i & 1023) < 64) add(show(old));   // read long after it was made
  ring[j] = i % 5 === 0 ? best : i % 5 === 1 ? w.label(i, o) : i % 5 === 2 ? w.nest(i) : i % 5 === 3 ? new Pair(best, o) : old;
  if (i % 997 === 0) { best.extra = 'more ' + i; best.again = [i]; kept.push(best); weak.set(best, 'w' + i); }   // grows after the move
  if (i % 1999 === 0) { best.position = new Vec(i, 0, 0); delete best.hitCount; kept.push(new Pair(best, w)); }
}
out.push(h, sum.toFixed(6), w.seen, kept.length);
for (const r of ring) out.push(show(r));
for (const k of kept.slice(0, 24)) out.push(k instanceof Pair ? show(k.a) + ' ' + ('hitCount' in k.a) : show(k) + ' ' + k.extra + ' ' + k.again + ' ' + weak.get(k) + ' ' + Object.keys(k).length);
globalThis.result = out.join('\n');
