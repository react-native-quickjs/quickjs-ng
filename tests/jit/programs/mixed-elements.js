// places that read and write typed arrays, arrays of ints, arrays of decimals and arrays of anything
const from = (n, f) => { const a = []; for (let i = 0; i < n; i++) a.push(f(i)); return a; };
function sum(a) { let s = 0; for (let i = 0; i < a.length; i++) s += a[i]; return s; }
function last(a) { let r; for (let i = 0; i < a.length; i++) r = a[i]; return r; }
function put(a, v) { for (let i = 0; i < a.length; i++) a[i] = v + i; return a; }
function one(a, i) { return a[i]; }
function check(got, want, what) { if (!Object.is(got, want)) throw Error(what + ": " + got + " instead of " + want); }
const N = 300, S = N * (N - 1) / 2;
function round(kinds, sum, last, put, one) {
    for (let r = 0; r < 60; r++) {
        for (const k of kinds) {
            const a = k === "bytes" ? Uint8Array.from({ length: N }, (x, i) => i & 255) : k === "ints" ? from(N, (i) => i) : k === "halves" ? from(N, (i) => i + 0.5) :
                k === "floats" ? Float64Array.from({ length: N }, (x, i) => i + 0.25) : from(N, (i) => i === 7 ? "7" : i);
            const want = k === "bytes" ? S - 256 * 44 : k === "ints" ? S : k === "halves" ? S + N / 2 : k === "floats" ? S + N / 4 : undefined;
            if (want !== undefined) check(sum(a), want, k); else check(sum(a).startsWith("217"), true, k);
            check(last(a), k === "bytes" ? 43 : k === "halves" ? 299.5 : k === "floats" ? 299.25 : 299, "last of " + k);
            check(one(a, N), undefined, "behind " + k);
            put(a, r % 3 === 2 ? 0.75 : 1);
            check(last(a), (k === "bytes" ? 43 : 299) + (r % 3 === 2 ? k === "bytes" ? 0 : 0.75 : 1), "changed " + k);
            check(a.length, N, "length of " + k);
        }
    }
}
const again = (f) => (0, eval)("(" + f + ")");
for (const kinds of [["bytes", "ints"], ["bytes", "text", "ints"], ["ints", "bytes", "text"], ["text", "ints", "bytes"], ["bytes", "halves"], ["ints", "bytes", "halves"],
    ["floats", "ints", "text"], ["bytes", "floats", "ints"], ["ints", "halves", "text", "bytes"]])
    round(kinds, again(sum), again(last), again(put), again(one));
print("mixed elements ok");
