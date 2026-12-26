// Strict code stores to a name that `with` found and that is gone by then: a ReferenceError, also when a typed array, which takes
// every number for an index of its own, is behind the object.
function env(proto) { return Object.create(proto, { NaN: { value: 100, configurable: true }, x: { value: 1, configurable: true } }); }
for (const proto of [new Int32Array(10), {}]) {
    for (const code of ["NaN = (delete o.NaN, 0)", "x = (delete o.x, 0)"]) {
        for (const strict of [true, false]) {
            const o = env(proto);
            let error = "none";
            try { Function("o", `with (o) { (function () { ${strict ? "'use strict';" : ""} ${code}; })(); }`)(o); } catch (e) { error = e.name; }
            if (error !== (strict ? "ReferenceError" : "none"))
                throw new Error(code + ", strict " + strict + ": " + error);
        }
    }
}
