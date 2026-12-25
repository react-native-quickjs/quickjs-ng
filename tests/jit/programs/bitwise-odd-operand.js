var TRAIN = false;
var vals = [undefined, null, true, false, 0, 1, -1, 7, 2147483647, -2147483648, 31, 32, 33];
function ops(a, b) {
  return [a | b, a & b, a ^ b, a << b, a >> b, a >>> b, a | 0, b >>> 0, (a >>> 1) | 0].join(",");
}
function run(n) {
  var h = "", i, j, k, o;
  for (i = 0; i < n; i++) {
    o = {};
    if (i & 1) o.x = i;
    h = ops(o.x, i & 3) + ";" + ((o.x | 0) + (o.y >>> 0));
  }
  for (j = 0; j < vals.length; j++)
    for (k = 0; k < vals.length; k++) h += "|" + ops(vals[j], vals[k]);
  return h;
}
var out = [run(TRAIN ? 20000 : 5)];
if (!TRAIN) {
  var obj = { valueOf: function () { out.push("valueOf"); return 3; } };
  out.push(ops(obj, 1), ops(1.5, undefined), ops("12", null), ops(undefined, 2.5));
}
(typeof print === "function" ? print : console.log)(out.join("\n"));
