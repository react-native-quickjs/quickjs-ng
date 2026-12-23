// String.prototype.match with an untouched regexp, join of an array of strings, and small arrays whose elements live in the object's own block:
// each short route must give what the general one gives, and must be left as soon as something it relies on is patched.
import { assert, assertThrows, assertArrayEquals } from "./assert.js";

const show = (m) => m === null ? "null" : JSON.stringify([[...m], m.index, m.input, m.groups && Object.entries(m.groups), m.indices && [...m.indices], Object.keys(m)]);
// an own property takes the regexp off the short route
const slow = (re) => { const r = new RegExp(re.source, re.flags); r.lastIndex = re.lastIndex; r.own = 1; return r; };
const wide = "\u0416\u{1F0A1}\u{1F0B1}x1", subjects = ["", "abc", "aXbXc", "aaa", "x1y22", wide, "a\nb", "ab".repeat(700)];
const regexps = [/b/, /b/g, /x*/g, /x*/y, /a/y, /(\w)(\d)?/, /(?<l>[a-z])(?<d>\d)/, /(?<l>[a-z])(?<d>\d)/d, /./u, /./gu, /./gs, /^b/m, /\u{1F0B1}/u, /[\u{1F0A1}-\u{1F0AE}]+/u, /nothing/, /nothing/g, /B/i];

for (const re of regexps)
    for (const s of subjects)
        for (const at of [0, 1, 3, 9999]) {
            const a = new RegExp(re.source, re.flags), b = slow(re);
            a.lastIndex = b.lastIndex = at;
            assert(show(s.match(a)), show(s.match(b)));
            assert(a.lastIndex, b.lastIndex);
            a.lastIndex = b.lastIndex = at;
            assert(show(a[Symbol.match](s)), show(b[Symbol.match](s)));
            assert(a.lastIndex, b.lastIndex);
        }

// a rope, a number and a string object as the subject
let rope = "";
for (let i = 0; i < 400; i++) rope += String.fromCharCode(97 + i % 26) + i;
assert(rope.match(/z(\d+)/)[1], "25");
assert(String.prototype.match.call(1234, /3/).index, 2);
assert(new String("abc").match(/c/).input, "abc");

// lastIndex that is no plain number
{
    const re = /a/y;
    let reads = 0;
    re.lastIndex = { valueOf() { reads++; return 1; } };
    assert("ba".match(re)[0], "a");
    assert(reads, 1);
    assert(re.lastIndex, 2);
    const fixed = Object.freeze(/a/g);
    assertThrows(TypeError, () => "ba".match(fixed));
}

// patched pieces are used
function patched(obj, key, desc, check) {
    const old = Object.getOwnPropertyDescriptor(obj, key);
    Object.defineProperty(obj, key, { configurable: true, ...desc });
    try { check(); } finally { if (old) Object.defineProperty(obj, key, old); else delete obj[key]; }
}
const P = RegExp.prototype, exec = P.exec, plain = /b/;
patched(P, "exec", { value: function (s) { return Object.assign(["patched"], { index: s.length }); }, writable: true }, () => assert("abc".match(plain)[0], "patched"));
patched(P, "exec", { value: () => 1, writable: true }, () => assertThrows(TypeError, () => "abc".match(plain)));
patched(P, "flags", { get() { return "g"; } }, () => { const r = /b/; r.exec = function (s) { const m = this.done ? null : exec.call(this, s); this.done = 1; return m; }; assert(show("abcb".match(r)), show(Object.assign(["b"], {}))); });
patched(P, "flags", { get() { throw new RangeError("flags"); } }, () => assertThrows(RangeError, () => "abc".match(plain)));
patched(P, Symbol.match, { value: () => "own match", writable: true }, () => assert("abc".match(plain), "own match"));
patched(P, Symbol.match, { value: undefined, writable: true }, () => assertThrows(TypeError, () => "a/b/c".match(plain)));
{
    const re = /b/;
    re[Symbol.match] = () => "instance";
    assert("abc".match(re), "instance");
    class Sub extends RegExp { exec(s) { const m = super.exec(s); if (m) m[0] += "!"; return m; } }
    assert("abc".match(new Sub("b"))[0], "b!");
    assert("abc".match(plain)[0], "b");
}

// join
const words = ["", "a", "bc", "\u0416", "\u{1F0A1}", "\u00e9", "x".repeat(300)], seps = [undefined, "", ",", "--", "\u0416", "\u00e9", "\u{1F0A1}"];
for (let n = 0; n < 6; n++)
    for (let k = 0; k < 40; k++) {
        const a = [];
        for (let i = 0; i < n; i++) a.push(words[(k * 5 + i * (k % 7 + 1)) % words.length]);
        for (const sep of seps) {
            let r = "";
            for (let i = 0; i < n; i++) r += (i ? (sep === undefined ? "," : sep) : "") + a[i];
            const j = a.join(sep);
            assert(j, r);
            assert(j.length, r.length);
            const o = {};
            o[j] = 1;
            assert(o[r], 1);
            assert(j === r && !(j < r) && !(j > r));
        }
    }
assert(["a", , "b"].join("-"), "a--b");
assert(["a", null, undefined, 1, "b"].join("-"), "a---1-b");
assert(["a", rope + "\u0416", "b"].join("") === "a" + rope + "\u0416b");
assert(Object.assign(["a", "b"], { length: 4 }).join("-"), "a-b--");
assert(["a", { toString() { return "o"; } }].join(), "a,o");
{
    const a = ["a", "b", "c"];
    assert(a.join({ toString() { a.length = 1; return "-"; } }), "a--");
    const big = "x".repeat(1 << 20), many = new Array(1100).fill(big);
    assertThrows(RangeError, () => many.join(""));
    Array.prototype[1] = "p";
    assert(["a", , "b"].join("-"), "a-p-b");
    delete Array.prototype[1];
}

// arrays with room
const make = [(n) => new Array(n), (n) => Array(n), (n) => new Array(n).map((x) => x), (n) => new Array(n).slice()];
for (const f of make)
    for (const n of [0, 1, 2, 4, 15, 16, 17, 40]) {
        const a = f(n), key = (x) => JSON.stringify(x) + x.length + Object.keys(x);
        const ref = [];
        ref.length = n;
        assert(key(a), key(ref));
        for (const b of [a, ref]) {
            for (let i = 0; i < n; i++) b[i] = "v" + i;
            b.push("p", "q", "r");
            b.splice(1, 2, "s", "t", "u");
            b.unshift("w");
        }
        assert(key(a), key(ref));
        for (const b of [a, ref]) {
            b.length = 2;
            b[5] = "far";
            b.shift();
            b.reverse();
            b.sort();
        }
        assert(key(a), key(ref));
        assert(a.concat(a).length, 2 * a.length);
        const g = f(n);
        g[n + 3] = 1;
        assert(Object.keys(g).join(), String(n + 3));
        assertThrows(TypeError, () => { const z = Object.freeze(f(n)); z.push(1); });
    }
assertArrayEquals(Array(1, 2, 3), [1, 2, 3]);
assertArrayEquals(["a", "b"].map((x) => x + x), ["aa", "bb"]);
assertArrayEquals([[1, 2], [3]].flatMap((x) => x), [1, 2, 3]);
