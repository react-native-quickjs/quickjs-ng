/* Loops over keys(), values() and entries() of arrays and typed arrays: what they give, how they end, and what the program can change on the way. */
function same(a, b, what) { if (String(a) !== String(b)) throw Error(what + ": " + String(a) + " and not " + String(b)); }
function keys(a) { let r = ""; for (const k of a.keys()) r += k + ","; return r; }
function vals(a) { let r = ""; for (const v of a.values()) r += v + ","; return r; }
function pairs(a) { let r = ""; for (const [k, v] of a.entries()) r += k + ":" + v + ","; return r; }
function whole(a) { let r = "", last; for (const p of a.entries()) { if (p === last) throw Error("one array for two pairs"); last = p; r += p + ","; } return r; }
function part(it, n) { let r = ""; for (const v of it) { r += v + ","; if (--n === 0) break; } return r; }
const want = (a, f) => { let r = ""; for (let i = 0; i < a.length; i++) r += f(i, a[i]) + ","; return r; };
for (let turn = 0; turn < 80; turn++)
    for (const a of [[], [1], [1, "two", 3.5, {}], [1, , 3], Object.freeze(["x", "y"]), [, ,], new Uint8Array(3), new Float64Array([1.5, NaN]), new Float32Array(2), [undefined, null]]) {
        same(keys(a), want(a, (i) => i), "keys"); same(vals(a), want(a, (i, v) => v), "values");
        same(pairs(a), want(a, (i, v) => i + ":" + v), "entries"); same(whole(a), want(a, (i, v) => i + "," + (v ?? "")), "entries as arrays");
    }
/* grown, cut and emptied on the way */
for (let turn = 0; turn < 60; turn++) {
    let a = [1, 2, 3], r = ""; for (const k of a.keys()) { r += k; if (k === 1) a.push(9); } same(r, "0123", "grown");
    a = [1, 2, 3, 4]; r = ""; for (const [k, v] of a.entries()) { r += k + "" + v; if (k === 1) a.length = 2; } same(r, "0112", "cut");
    a = [{ n: 1 }, { n: 2 }]; r = 0; for (const [k, v] of a.entries()) { a[k] = null; r += v.n; } same(r, 3, "elements dropped while they are in use");
    a = [1, 2, 3]; const it = a.values(); same(part(it, 2), "1,2,", "left early"); same([...it], "3", "and taken up again"); a.push(4); same([...it], "", "an iterator that ended stays so");
    let k = 0; for (const [i, v] of (() => [[], {}, "s"])().entries()) k += i; same(k, 3, "an array only the iterator holds");
}
/* a hole reads the prototype */
Array.prototype[1] = "up"; same(vals([1, , 3]), "1,up,3,", "a hole with a prototype"); same(pairs([1, , 3]), "0:1,1:up,2:3,", "a pair of it"); delete Array.prototype[1];
const g = [1, 2, 3]; Object.defineProperty(g, 1, { get() { return "got"; } }); same(vals(g), "1,got,3,", "a getter"); same(pairs(g), "0:1,1:got,2:3,", "a pair of it");
same(keys({ __proto__: Array.prototype, length: 3 }), "0,1,2,", "like an array");
const P = Object.getPrototypeOf([].values()), next = P.next; let calls = 0;
P.next = function () { calls++; return next.call(this); }; same(keys([1, 2]), "0,1,", "a changed next"); same(calls, 3, "calls of it"); P.next = next;
