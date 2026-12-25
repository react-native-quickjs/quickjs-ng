// The program ends while functions that compiled code made not long ago are still there, and with them the homes of the variables they share,
// which functions still interpreted stored to. The engine takes everything down without freeing a home twice.
function make(i) {
  let v = null;
  const get = () => v, set = (x) => { v = x; };
  return [get, set];
}
const kept = [];
globalThis.holder = { inner: { kept } };     // freed one after the other in the last collection
for (let i = 0; i < 20000; i++) kept[i % 100] = make(i);
for (const m of kept) m[1](m);
for (const m of kept) if (m[0]() !== m) throw new Error("another value");
print("ok");
