// A large array of strings that nothing holds any more is freed as a whole, also without collections in pieces, and no later collection finds a part of it.
import * as std from "qjs:std";
function drop(n, k) { let a = []; for (let i = 0; i < n; i++) a.push("element " + i + " of " + k); a = a.map(s => s + "!"); return a[n - 1].length; }
const keep = [];
for (let k = 0; k < 40; k++) {
    drop(5000, k);
    for (let i = 0; i < 5000; i++) keep[i] = "kept " + i + " in " + k;      // uses the freed blocks again
    if (k % 8 === 7) std.gc();
    for (let i = 0; i < 5000; i++) if (keep[i] !== "kept " + i + " in " + k) throw Error("a string that is in use has changed");
}
print("ok");
