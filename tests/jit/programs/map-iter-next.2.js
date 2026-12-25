var TRAIN = true; 
var NL = String.fromCharCode(10);
var setNext = Object.getPrototypeOf(new Set().values()).next;
function walk(it, limit) {
  var h = 0, r, n = 0;
  for (r = it.next(); !r.done && n < limit; r = it.next(), n++) {
    var v = r.value;
    h = (h * 31 + (Array.isArray(v) ? v[0] * 7 + v[1] : v)) | 0;
  }
  return (h * 3 + (r.done ? 1 : 0) + (r.value === undefined ? 2 : 0)) | 0;
}
function kIter(n, mode) {
  var m = new Map([[1, 2], [3, 4], [5, 6]]), s = new Set([1, 2, 3, 4]), i, h = 0, it, r;
  for (i = 0; i < n; i++) {
    h = (h + walk(m.entries(), 10) + walk(m.keys(), 10) + walk(m.values(), 10) + walk(s.values(), 10) + walk(s.entries(), 10)) | 0;
    if (mode === 1 && (i & 7) === 3) {
      it = m.entries(); r = it.next(); m.delete(3); m.set(7, 8); h = (h + walk(it, 10)) | 0; m.delete(7); m.set(3, 4);
      it = s.values(); it.next(); s.clear(); h = (h + walk(it, 10)) | 0; s.add(1); s.add(2); s.add(3); s.add(4);
      it = s.values(); while (!it.next().done) {} r = it.next(); h = (h + (r.done ? 5 : 0)) | 0;
    }
    if (mode === 2 && i === 5) {
      try { setNext.call(m.entries()); h = (h + 1) | 0; } catch (e) { h = (h + (e instanceof TypeError ? 100 : 200)) | 0; }
      try { m.entries().next.call({}); } catch (e) { h = (h + (e instanceof TypeError ? 1000 : 2000)) | 0; }
    }
  }
  return h;
}
var out = ['train ' + kIter(3000, 0)];
if (!TRAIN) { out.push(kIter(3000, 0)); out.push(kIter(3000, 1)); out.push(kIter(3000, 2)); out.push(kIter(3000, 0)); }
print(out.join(NL));
