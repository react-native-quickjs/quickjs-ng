CFG = null;
CFG = { n: 3 };
NS = null;
NS = { k: 5 };
let gets = 0;
var hook = function () { };
class P {
  constructor(a) { this.a = a; }
  get() { return this.a; }
}
function work(v) {
  let s = 0;
  for (let i = 0; i < 2000; i++) s += v.get() + new P(i & 1).get() + CFG.n + NS.k;
  return s;
}
hook();
let t = 0;
for (let k = 0; k < 100; k++) t += work(new P(1));
print(t + ":" + gets);
