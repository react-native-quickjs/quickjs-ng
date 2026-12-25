var TRAIN = true; 
var slots = [null, null, null, null, null, null, null, null], log = [];
function memo(create, k) {
  var cell = { v: null, k: k };
  slots[k & 7] = cell;
  var v = create();
  cell.v = v;
  return v;
}
function memo3(create, k) {
  var cell = { v: null, k: k };
  var v = create();
  cell.v = v;
  return v;
}
function twice(create) { return create() + create(); }
function Comp(props) {
  return memo(function () { return props.a * 3 + props.b; }, props.k);
}
function Comp2(props, n) {
  return twice(function () { return props.a + n; });
}
function Comp3(props) {
  var r = memo3(function () { return props.a - arguments.length; }, props.k);
  return r + arguments.length;
}
function run(n, odd) {
  var i, h = 0, p, r;
  for (i = 0; i < n; i++) {
    p = { a: i & 255, b: 1, k: i };
    if (odd && (i & 31) === 7) p.a = "s" + i;
    if (odd && (i & 63) === 9) p.b = 2.5;
    r = Comp(p);
    h = (h * 31 + (typeof r === "number" ? r : r.length)) | 0;
    r = Comp2(p, i & 3);
    h = (h * 31 + (typeof r === "number" ? r : r.length)) | 0;
    r = Comp3(p);
    h = (h * 31 + (typeof r === "number" ? r : r.length)) | 0;
  }
  var s = "";
  for (i = 0; i < 8; i++) s += slots[i].k + ":" + slots[i].v + ",";
  return h + " " + s;
}
var N = TRAIN ? 30000 : 3000, out = [];
out.push(run(N, false), run(N, !TRAIN));
(typeof print === "function" ? print : console.log)(out.join("\n"));
