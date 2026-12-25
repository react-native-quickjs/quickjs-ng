var TRAIN = true; 
var fiber = null, hooks = null, prev = null;
function dispatch(f, q, action) { q.pending = action; f.lanes = (f.lanes + 1) | 0; return f.lanes; }
function nextHook() {
  var h = { state: null, queue: null, next: null };
  if (hooks === null) fiber.first = hooks = h;
  else hooks = hooks.next = h;
  return h;
}
function mountState(init) {
  var h = nextHook();
  h.state = init;
  h.queue = { pending: null };
  return [h.state, dispatch.bind(null, fiber, h.queue)];
}
function updateState(init) {
  var h = nextHook();
  h.state = (prev !== null && (init & 1) ? prev.state : init) - 1;
  h.queue = { pending: null };
  prev = prev !== null ? prev.next : null;
  return [h.state, dispatch.bind(null, fiber, h.queue)];
}
var OnMount = { useState: mountState }, OnUpdate = { useState: updateState }, H = null;
function Comp(p, keep, u1, u2, u3, u4, u5) {
  var a = H.useState(p.id);
  var b = H.useState(p.k);
  return a[0] + b[0];
}
function CompSet(p) {
  var a = H.useState(p.id);
  var set = a[1];
  return a[0] + set(p.k) * 2 + set.length + (set.name === "bound dispatch" ? 1 : 0);
}
function CompKeep(p, keep) {
  var a = H.useState(p.id);
  keep[p.k & 3] = a;
  return a[0] + a.length;
}
function CompX(p) { return p.id + 1; }
function CompY(p) { return p.k * 2; }
var prevs = [null, null, null, null, null];
function render(Cmp, p, i, keep, slot) {
  fiber = { lanes: 0, first: null };
  hooks = null;
  prev = prevs[slot];
  H = i < 4 ? OnMount : OnUpdate;
  var r = Cmp(p, keep);
  prevs[slot] = fiber.first;
  return r;
}
function run(n, odd) {
  var i, h = 0, keep = [null, null, null, null], p, r;
  prevs = [null, null, null, null, null];
  for (i = 0; i < n; i++) {
    p = { id: i & 255, k: (i >> 3) & 7 };
    if (odd && (i & 31) === 7) p.id = "s" + i;
    if (odd && (i & 63) === 9) p.k = 1.5;
    if (odd && (i & 15) === 13 && prevs[0] !== null && prevs[0].next !== null) prevs[0].next = { extra: i, state: "x" + i, queue: null, next: null };
    r = render(Comp, p, i, keep, 0);
    h = (h * 31 + (typeof r === "number" ? r : r.length)) | 0;
    r = render(CompSet, p, i, keep, 1);
    h = (h * 31 + (typeof r === "number" ? r | 0 : r.length)) | 0;
    r = render(CompKeep, p, i, keep, 2);
    h = (h * 31 + (typeof r === "number" ? r | 0 : r.length)) | 0;
    r = render(CompX, p, i, keep, 3) + render(CompY, p, i, keep, 4);
    h = (h * 31 + (typeof r === "number" ? r | 0 : r.length)) | 0;
  }
  return h + " " + keep.map(function (a) { return a === null ? "-" : a[0] + ":" + a.length + ":" + typeof a[1]; }).join(",");
}
var N = TRAIN ? 30000 : 3000, out = [];
out.push(run(N, false), run(N, !TRAIN));
(typeof print === "function" ? print : console.log)(out.join("\n"));
