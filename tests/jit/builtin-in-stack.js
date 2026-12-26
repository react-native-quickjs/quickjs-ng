// An error thrown in a callback shows the builtin that called it, also when the code was compiled by an earlier run.
function thrower(x) { if (x === 777) throw new Error("t"); return x + 1; }
function viaMap(a) { return a.map(function cb(x) { return thrower(x); }); }
function viaReduce(a) { return a.reduce(function cb(s, x) { return s + thrower(x); }, 0); }
function viaEach(a) { let s = 0; a.forEach(function cb(x) { s += thrower(x); }); return s; }
function viaSort(a) { return a.slice().sort(function cb(p, q) { thrower(p); thrower(q); return p - q; }); }
function viaFind(a) { return a.find(function cb(x) { return thrower(x) === 0; }); }
const a = [1, 2, 3, 4, 5, 6];
for (const [f, name] of [[viaMap, "map"], [viaReduce, "reduce"], [viaEach, "forEach"], [viaSort, "sort"], [viaFind, "find"]]) {
    for (let i = 0; i < 20000; i++) f(a);
    let stack = "";
    try { f([1, 777, 3]); } catch (e) { stack = e.stack; }
    const lines = stack.trim().split("\n").filter(l => l !== "Error: t").map(l => l.trim().split(" ").slice(1, 3).join(" "));
    if (!lines[0].startsWith("thrower ") || !lines[1].startsWith("cb ") || (lines[2] !== name + " (native)" && lines[2] !== "Array." + name + " (<anonymous>)") || !lines[3].startsWith(f.name + " "))
        throw new Error(name + ": " + stack);
}
print("ok");
