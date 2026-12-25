/* iterator results, each a new object, held by compiled code across allocations */
var mp = new Map(), held = [], box = { v: null }, i;
for (i = 0; i < 64; i++) mp.set(i, "v" + i);
function iter(n) {
  var h = 0, i, it, r, e, x;
  for (i = 0; i < n; i++) {
    it = mp.entries();
    for (r = it.next(); !r.done; r = it.next()) {
      e = r.value;
      h = (h + e[0] + e[1].length) | 0;
      if ((i & 4095) === 0) held.push(e);
      /* a field's old value, a new object, read after the field is written again and another object is made */
      box.v = { k: i };
      x = box.v;
      box.v = { k: e[0] };
      r = it.next();
      h = (h + x.k + box.v.k) | 0;
      if (r.done) break;
      e = r.value;
      h = (h + e[0] + e[1].length + x.k) | 0;
    }
  }
  return h;
}
var t = 0;
for (i = 0; i < 4; i++) t = (t + iter(20000)) | 0;
for (i = 0; i < held.length; i++) t = (t + held[i][0]) | 0;
print(t);
