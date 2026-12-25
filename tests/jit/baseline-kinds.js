// Baseline code of a field read that found own fields goes on being right when the same shape is found with the field elsewhere: on the
// prototype, behind a getter, or nowhere.
class Base { get g() { return "getter"; } m() { return "method"; } }
class A extends Base { constructor(k) { super(); this.pad = "pad" + k; this.x = k; } }
function own1(o) { return o.v; }
function chain(o) { return o.type.v; }
function call(o) { return o.type.f(1); }
function run(n, make, f, want) {
  for (let i = 0; i < n; i++) { const o = make(i), r = f(o); if (r !== want(i)) throw new Error(f.name + " " + i + ": " + String(r)); }
}
const protoV = { v: "proto", f(x) { return "proto" + x; } };
const ownV = i => ({ v: i, f: x => i + x });
const other = i => { const o = Object.create(protoV); o.first = "wrong"; o.second = i; return o; };
const getter = { get v() { return "got"; }, get f() { return x => "got" + x; } };
const viaGetter = i => { const o = Object.create(getter); o.first = "wrong"; o.second = i; return o; };
for (let round = 0; round < 6; round++) {
  // far more turns than it takes to make baseline code while only own fields are seen
  run(60000, ownV, own1, i => i);
  run(60000, i => ({ type: ownV(i) }), chain, i => i);
  run(60000, i => ({ type: ownV(i) }), call, i => i + 1);
  for (const [make, name] of [[other, "proto"], [viaGetter, "got"]]) {
    run(300, make, own1, () => name);
    run(300, i => ({ type: make(i) }), chain, () => name);
    run(300, i => ({ type: make(i) }), call, () => name + "1");
  }
  run(300, i => ({ first: 1, second: i }), own1, () => undefined);
}
const a = new A(1);
for (let i = 0; i < 50000; i++) if (a.g !== "getter" || a.m() !== "method" || a.x !== 1) throw new Error("class " + i);
print("ok");
