var TRAIN = true; 
function Tree() {}
Tree.prototype.root_ = null;
Tree.Node = function (key, value) { this.key = key; this.value = value; };
Tree.Node.prototype.left = null;
Tree.Node.prototype.right = null;
/* top-down splay: the first link on each side is stored into the fresh node, the others into nodes that mostly have the field */
Tree.prototype.splay_ = function (key) {
  if (!this.root_) return;
  var dummy, left, right;
  dummy = left = right = new Tree.Node(null, null);
  var current = this.root_, turns = 0;
  while (true) {
    if (++turns > 2000) throw new RangeError("cycle");
    if (key < current.key) {
      if (!current.left) break;
      if (key < current.left.key) { var tmp = current.left; current.left = tmp.right; tmp.right = current; current = tmp; if (!current.left) break; }
      right.left = current; right = current; current = current.left;
    } else if (key > current.key) {
      if (!current.right) break;
      if (key > current.right.key) { var tmp = current.right; current.right = tmp.left; tmp.left = current; current = tmp; if (!current.right) break; }
      left.right = current; left = current; current = current.right;
    } else break;
  }
  left.right = current.left; right.left = current.right; current.left = dummy.right; current.right = dummy.left;
  this.root_ = current;
};
Tree.prototype.insert = function (key, value) {
  if (!this.root_) { this.root_ = new Tree.Node(key, value); return; }
  this.splay_(key);
  if (this.root_.key == key) return;
  var node = new Tree.Node(key, value);
  if (key > this.root_.key) { node.left = this.root_; node.right = this.root_.right; this.root_.right = null; }
  else { node.right = this.root_; node.left = this.root_.left; this.root_.left = null; }
  this.root_ = node;
};
var log = [];
function show(o, d) { return o ? "(" + (d < 9 ? show(o.left, d + 1) : "") + o.key + ":" + Object.keys(o).join("") + (d < 9 ? show(o.right, d + 1) : "") + ")" : "."; }
function many(t, n, seed) { var i, s = 0; for (i = 0; i < n; i++) { seed = (seed * 1103515245 + 12345) & 0x7fffffff; t.insert(seed % 997, i); t.splay_((seed >> 8) % 997); s = (s * 3 + t.root_.key) | 0; } return s; }
var out = [], i, a = 0, t;
for (i = 0; i < 40; i++) { t = new Tree(); a = (a + many(t, 600, i)) | 0; }
out.push("train " + a);
/* the edits are code the program makes at run time: the analysis of the program does not see them */
if (!TRAIN) (0, eval)(`var tr = function (f) { try { return String(f()); } catch (e) { return "throws " + e.constructor.name; } };
  var P = Tree.Node.prototype;
  var go = function (edit, seed) {
    var t = new Tree(), r = tr(() => many(t, 24, seed)), i, n = [];
    (function walk(o, d) { if (!o || d > 30) return; n.push(o); walk(o.left, d + 1); walk(o.right, d + 1); })(t.root_, 0);
    if (edit) edit(n, t);
    for (i = 0; i < 6; i++) r += " " + tr(() => many(t, 5, seed + i * 77));
    out.push(r + " " + tr(() => show(t.root_, 0)));
  };
  go(null, 5); go(null, 6);
  go(function (n) { n.forEach(function (o, i) { if (i & 1) o.extra = i; }); }, 7);
  go(function (n) { Object.preventExtensions(n[1]); Object.seal(n[3]); }, 8);
  go(function (n) { Object.freeze(n[2]); }, 9);
  go(function (n, t) { t.root_ = { key: 500, value: 1, left: t.root_ }; }, 10);
  go(function (n, t) { t.root_ = new Proxy(t.root_, { set: function (o, k, x) { log.push(String(k)); o[k] = x; return true; } }); }, 11);
  go(function (n) { n.forEach(function (o, i) { if (i % 3 == 0) delete o.left; if (i % 4 == 0) delete o.right; }); }, 12);
  Object.defineProperty(P, "left", { set: function (x) { log.push("L" + this.key); }, get: function () { return null; }, configurable: true }); go(null, 13);
  Object.defineProperty(P, "left", { value: null, writable: false, configurable: true }); go(null, 14);
  Object.defineProperty(P, "left", { value: null, writable: true, configurable: true }); go(null, 15);
  delete P.right; go(null, 16); P.right = null; go(null, 17);
  delete P.right; Object.setPrototypeOf(P, { set right(x) { log.push("R"); }, get right() { return null; } }); go(null, 18);
  out.push(log.join());
`);
globalThis.result = out.join("\n");
