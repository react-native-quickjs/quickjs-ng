var TRAIN = true; 
function Node(t) {
  this.tag = t; this.key = null; this.type = null; this.state = null; this.ret = null; this.index = 0; this.ref = null; this.props = null; this.memo = null;
  this.queue = null; this.deps = null; this.mode = 3; this.flags = 0; this.subFlags = 0; this.dels = null; this.lanes = 0; this.childLanes = 0; this.alt = null;
  this.a = 1; this.b = 2; this.c = 3; this.sub = 0; this.child = null; this.sibling = null;
}
function bump(n, mode) {
  var s = 0, k = n.child;
  if (mode === 0) { n.sub = n.sub + n.a; s = n.b; }
  else { n.c = n.c + n.sub; s = n.tag + n.c; n.a = s & 7; }
  while (k !== null) { s = (s + k.a + k.tag) | 0; k.sub = k.sub + 1; k = k.sibling; }
  return s;
}
function link(ns) { var i; for (i = 0; i < ns.length; i++) { ns[i].child = ns[(i + 1) % ns.length]; ns[i].child.sibling = ns[(i + 2) % ns.length].sibling === null ? ns[(i + 2) % ns.length] : null; } return ns; }
function drive(nodes, mode, rounds) {
  var r, i, t = 0;
  for (r = 0; r < rounds; r++) for (i = 0; i < nodes.length; i++) t = (t + bump(nodes[i], mode)) | 0;
  return t;
}
var out = [], t = 0, i, nodes = [];
for (i = 0; i < 8; i++) nodes.push(new Node(i));
link(nodes);
var odd = new Node(99); odd.extra = 1; odd.child = nodes[0]; for (i = 0; i < 300; i++) { bump(odd, 0); bump(odd, 1); }
t = (t + drive(nodes, 0, 600) + (TRAIN ? drive(nodes, 1, 600) : 0)) | 0;
out.push('train ' + t);
if (!TRAIN) {
  function show(f) { try { return String(f()); } catch (e) { return 'E:' + e.name; } }
  function fresh(k) { var r = []; for (var j = 0; j < k; j++) r.push(new Node(j)); return link(r); }
  out.push(show(function () { return drive(fresh(8), 0, 2000); }));
  out.push(show(function () { return drive(fresh(8), 0, 2000) + ':' + drive(fresh(8), 1, 10); }));
  out.push(show(function () { var ns = fresh(4); ns[2] = { sub: 5, a: 2, tag: 9, b: 4, c: 6 }; return drive(ns, 0, 500) + ':' + drive(ns, 1, 500); }));
  out.push(show(function () { var ns = fresh(4); Object.defineProperty(ns[1], 'c', { value: 3, writable: false }); return drive(ns, 1, 50); }));
  out.push(show(function () { var ns = fresh(4); Object.defineProperty(ns[1], 'c', { get: function () { return 7; }, set: function (v) {} }); return drive(ns, 1, 50) + ':' + drive(ns, 0, 50); }));
  out.push(show(function () { var ns = fresh(4); delete ns[3].b; return drive(ns, 0, 50); }));
  out.push(show(function () { var ns = fresh(4); ns[0].extra = 1; return drive(ns, 1, 50) + ':' + drive(ns, 0, 50); }));
  out.push(show(function () { var ns = fresh(4); Object.freeze(ns[2]); return drive(ns, 0, 50); }));
  out.push(show(function () { var ns = fresh(4), p = Object.create(ns[0]); ns[1] = p; return drive(ns, 1, 50) + ':' + drive(ns, 0, 50); }));
  out.push(show(function () { return drive(fresh(8), 1, 2000); }));
}
var text = out.join('\n'), hsh = 0;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
globalThis.dump = text;
