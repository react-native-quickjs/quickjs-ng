var TRAIN = false;
const out = [];
// strings made before the loop are used after it; in the loop only the concatenation makes references
class Lines {
  constructor(bar) { this.bar = bar; this.n = 0; }
  // the loop of a method that is expanded in its caller: its concatenation is the first thing in the method that makes a reference
  join(a, b, m) { let r = a; for (let i = 0; i < m; i++) r = r + b; return r; }
  flip(t) { let r = ''; for (let i = 0; i < t.length; i++) r = r + String.fromCharCode(t.charCodeAt(i) ^ 1); return r; }
  same(t, m) { let s = t; for (let i = 0; i < m; i++) s = s + String.fromCharCode(97 + (i * 7 + t.length) % 25); const d = this.flip(s), e = this.flip(d); return s.length + this.bar + (e === s) + this.bar + (d === s) + this.bar + s.slice(0, 20); }
  fill(a) { const c = []; for (let i = 0; i < 40; i++) c.push(a + i + '-' + i, [i], { i }); return c.length; }   // new strings, in what the loop let go
  one(a, b, m) { this.n = (this.n + m) & 0xffff; const head = a + b, tail = b + a, r = this.join(b, a, m), k = this.fill(a); return head + this.bar + r.length + this.bar + tail + k; }
  two(a, b, m) { const head = a + b, r = this.join(b, a, m), k = this.fill(b), q = this.join(head, b, m); return head + this.bar + r.length + this.bar + q.length + this.bar + (r === q) + this.bar + head; }
  nest(a, b, m) { let all = a + b, n = 0; for (let k = 0; k < 3; k++) { const keep = all + k, r = this.join(a, b, m); n += this.fill(a); all = keep + r.length; n += keep.length; } return all + n; }
}
const L = new Lines('|'), one = (a, b, m) => L.one(a, b, m), two = (a, b, m) => L.two(a, b, m), nest = (a, b, m) => L.nest(a, b, m);
let h = 0;
const mix = (v) => { for (let k = 0; k < v.length; k++) h = (h * 31 + v.charCodeAt(k)) | 0; };
for (let i = 0; i < 400; i++) { mix(one('first ' + i, 'second ' + i, 300)); mix(two('third ' + i, 'fourth ' + i, 300)); mix(nest('fifth ' + i, 'sixth ' + i, 200)); mix(L.same('t' + i, 300)); }
out.push(h, L.n);
for (const m of [0, 1, 63, 64, 65, 66, 67, 130, 131, 500]) out.push(one('a' + m, 'b' + m, m), two('c' + m, 'd' + m, m), nest('e' + m, 'f' + m, m));
for (let i = 0; i < 12; i++) out.push(one('long ' + i, 'y', 7000), two('long ' + i, 'z', 7000), nest('long ' + i, 'w', 7000), L.same('long ' + i, 8192));   // the loop is interrupted
globalThis.result = out.join('\n');
