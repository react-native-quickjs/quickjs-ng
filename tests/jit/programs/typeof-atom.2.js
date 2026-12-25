var TRAIN = true; 
function kind(v) {
  if (typeof v === "object") return v === null ? 1 : 2;
  if (typeof v === "string") return 3;
  if (typeof v === "function") return 4;
  if (typeof v === "number") return 5;
  if (typeof v === "undefined") return 6;
  if (typeof v !== "boolean") return 7;
  return 8;
}
function same(a, b) { return (a === b ? 1 : 0) + (a == b ? 2 : 0) + (a !== b ? 4 : 0); }
var vals = ["a", 3, null, {}, [1], undefined, true, 2.5, function () {}, "", 10n, Symbol("s")];
var keys = Object.keys({ alpha: 1, beta: 2, gamma: 3 });
var out = [], h = 0, i;
for (i = 0; i < 400; i++) { h += kind(vals[i % 12]); h += same(keys[i % 3], keys[(i + 1) % 3]); h += same(typeof vals[i % 12], "number"); }
out.push(h);
if (!TRAIN) {
  var built = ["al", "pha"].join(""), tb = "obj" + "ect".slice(0);
  out.push(same(keys[0], built), same(built, keys[0]), same(keys[0], "alpha"), same(keys[1], "gamma"));
  out.push(same(typeof {}, tb), same(tb, typeof {}), same(typeof 1, tb), same(typeof "x", "str" + "ing"));
  out.push(same("été", ["é", "té"].join("")), same(keys[2], "gam" + "ma"), same("gamma", "gamma"));
  for (i = 0; i < 12; i++) out.push(kind(vals[i]));
  out.push(typeof document, typeof 10n === "bigint", typeof Symbol() === "symbol");
}
print(out.join(","));
