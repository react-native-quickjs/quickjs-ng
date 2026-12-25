// A captured variable lives as long as the compiled function that makes closures of it runs, also when every closure made so far is gone and a
// collection came between.
let held = null;
function churn(n) {
  let a = null;
  for (let i = 0; i < n; i++) a = { i, a: i & 7 ? a : null };
  return a;
}
function make(k) {
  let v = { k };
  held = () => v;                       // stored: it is there after the collection, and with it the variable's home
  churn(30000);
  const seen = held().k;
  held = null;                          // the only function that names the variable goes
  churn(30000);
  const others = [];
  for (let i = 0; i < 50; i++) { let o = { i }; others.push(() => o); }
  const f = () => v, g = (x) => { v = x; };
  churn(30000);
  const first = f().k;
  g({ k: k + 1 });
  for (let i = 0; i < 50; i++) if (others[i]().i !== i) throw new Error("another function's variable changed");
  return [seen, first, f().k].join();
}
for (let i = 0; i < 400; i++) {
  const r = make(i);
  if (r !== [i, i, i + 1].join()) throw new Error("call " + i + ": " + r);
}
print("ok");
