// An object with so many names that they do not fit where shapes are, and many objects with some hundred names of their own.
function check(ok, what) { if (!ok) throw Error(what); }

const N = 2500000, o = {};
for (let i = 0; i < N; i++) o["k" + i] = i;
check(o.k0 === 0 && o.k77777 === 77777 && o["k" + (N - 1)] === N - 1, "values");
let n = 0;
for (const k in o) { if (n === 5 && k !== "k5") throw Error("order"); n++; }
check(n === N, "for-in " + n);
for (let i = 0; i < N; i += 2) delete o["k" + i];
check(Object.keys(o).length === N / 2 && o.k1 === 1 && !("k2" in o), "after delete");
const c = Object.assign({}, { a: 1 });
check(c.a === 1, "others");

const all = [];
for (let i = 0; i < 3000; i++) {
    const p = {};
    for (let k = 0; k < 150; k++) p["n" + i % 50 + "_" + k] = k;
    all.push(p);
}
for (let i = 0; i < 3000; i++) check(all[i]["n" + i % 50 + "_149"] === 149 && Object.keys(all[i]).length === 150, "object " + i);
let sum = 0;
for (let r = 0; r < 30; r++) for (const k in all[r]) sum += all[r][k];
check(sum === 30 * 149 * 75, "for-in of the others " + sum);
