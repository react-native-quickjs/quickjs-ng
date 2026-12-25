var TRAIN = true; 
var head = null, tail = null, cur = null, junk = [];
function link(prev) {
  var o = { a: prev.a, b: prev.b, tag: prev.tag, next: null, pair: [prev.b, prev.a, prev.tag] };
  if (tail === null) head = tail = o;
  else tail = tail.next = o;
  return tail;
}
function step(prev, k) {
  var h = link(prev);
  var f = function () { return h.a + k; };
  return [h.a + h.b, f.bind(null, k), h];
}
function churn(i) { var a = [], j; for (j = 0; j < 40; j++) a.push({ j: j, s: "x" + i }); junk[i & 7] = a; }
function run(n, odd) {
  var i, r, s = 0, src = { a: 1, b: 2, tag: "p" };
  head = tail = null;
  for (i = 0; i < n; i++) {
    src = (odd && (i & 15) === 5) ? { tag: "q", b: i, a: i * 2 } : { a: i, b: i & 3, tag: "p" };
    r = step(src, i & 7);
    s = (s + r[0] + r[1]() + (r[2] === tail ? 1 : 0)) | 0;
    if ((i & 63) === 0) churn(i);
    if ((i & 255) === 0) head = tail = null;
  }
  var c = 0, p = head, t = "";
  while (p !== null) { c++; t = p.tag + p.a + p.pair[2] + (p.pair[1] === p.a) + p.pair[0]; p = p.next; }
  return s + "/" + c + "/" + t;
}
function B() { this.v = arguments.length; }
function bounds(n) {
  var out = [], i, g, x = { m: 3 };
  function add(a, b, c) { return (this && this.m | 0) + a + (b | 0) + (c | 0); }
  for (i = 0; i < n; i++) {
    g = add.bind(x, i, i & 1);
    if (i < 3) out.push(g.name + ":" + g.length + ":" + g(5));
    if (i === n - 1) out.push(g(1, 2) + "," + add.bind(null).length + "," + add.bind(x, 1, 2, 3, 4).length);
  }
  var BB = B.bind(null, 1, 2), o = new BB(3);
  out.push(o.v, o instanceof B, o instanceof BB, BB.name, typeof BB.prototype);
  Object.defineProperty(add, "name", { value: "renamed" });
  out.push(add.bind(null).name);
  return out.join(" ");
}
var N = TRAIN ? 20000 : 3000, out = [];
out.push(run(N, false), run(N, !TRAIN), bounds(TRAIN ? 2000 : 50));
(typeof print === "function" ? print : console.log)(out.join("\n"));
