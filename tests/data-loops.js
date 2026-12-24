// Loops over strings, arrays and typed arrays give what one element at a time gives, for every length and place
import { assert } from "./assert.js";

const abc = "Az@[`{ z\u007fmQ019xY~";
function make(n, seed, extra) {
    let s = "";
    for (let i = 0; i < n; i++) s += abc[(i * 7 + seed) % abc.length];
    return extra === undefined ? s : s.slice(0, n >> 1) + extra + s.slice(n >> 1);
}
function caseOf(s, lower) {
    let r = "";
    for (const c of s) {
        const k = c.charCodeAt(0);
        r += lower ? (k >= 65 && k <= 90 ? String.fromCharCode(k + 32) : c) : (k >= 97 && k <= 122 ? String.fromCharCode(k - 32) : c);
    }
    return r;
}
function last(s, t, from) {
    for (let i = Math.min(from, s.length - t.length); i >= 0; i--) {
        let j = 0;
        while (j < t.length && s[i + j] === t[j]) j++;
        if (j === t.length) return i;
    }
    return -1;
}
for (let n = 0; n < 70; n++) {
    const s = make(n, n);
    assert(s.toLowerCase(), caseOf(s, true));
    assert(s.toUpperCase(), caseOf(s, false));
    assert(make(n, n, "\u00c4").toLowerCase(), caseOf(make(n, n, "\u00e4"), true));
    assert(make(n, n, "\u4e2dA").toLowerCase(), caseOf(make(n, n, "\u4e2da"), true));
    for (const t of ["z", "zm", "\u007f", "#", "Az", "", "\u4e2d", s.slice(0, 3), s])
        for (const from of [0, 1, 14, 15, 16, 17, 31, 32, 33, n]) assert(s.lastIndexOf(t, from), last(s, t, from));
    assert(make(n, n, "\u4e2d").lastIndexOf("z"), last(make(n, n, "\u4e2d"), "z", 1000));
}

// repeat and padding, narrow and wide, up to and across the copies' sizes
for (const u of ["a", "ab", "xyz", "\u4e2d", "a\u4e2d", "0123456789abcdefg"])
    for (let n = 0; n < 40; n++) {
        let r = "";
        for (let i = 0; i < n; i++) r += u;
        assert(u.repeat(n), r);
        for (const base of ["", "q", "\u4e2e"]) {
            const pad = r.slice(0, Math.max(n - base.length, 0));
            assert(base.padStart(n, u), pad + base);
            assert(base.padEnd(n, u), base + pad);
        }
    }

// a value among others that share half of its bits, or are the same number in another form
const o = {}, zero = [0, -0], half = [4294967296.5, 1.5, 2.5];
const values = [7, 7.5, 0, -0, NaN, Infinity, -Infinity, -1, 2147483647, 2147483648, -2147483648, 5e-324, undefined, null, true, false, "s", o, 10n, Symbol.iterator];
const same = (a, b) => a === b || (a !== a && b !== b);
const f = new Float64Array(1);
const boxed = (x) => { f[0] = x; return f[0]; };
for (const v of values)
    for (let n = 0; n < 12; n++)
        for (let at = 0; at <= n; at++) {
            const a = [];
            for (let i = 0; i < n; i++) a.push(i & 1 ? {} : half[i % 3]);
            if (at < n) a[at] = v;
            const want = at < n ? at : -1;
            assert(a.indexOf(v), v !== v ? -1 : want);
            assert(a.includes(v), at < n);
            if (typeof v === "number") {
                if (at < n) a[at] = boxed(v);
                assert(a.indexOf(v), v !== v ? -1 : want);
                assert(a.indexOf(boxed(v)), v !== v ? -1 : want);
            }
            for (const w of values) assert(a.includes(w), a.some((x) => same(x, w)));
        }
assert([1, 2, 3, 4, 5, -0].indexOf(0), 5);
assert([1, 2, 3, 4, 5, 0].indexOf(-0), 5);
assert([0, 1, 2, 3, 0].indexOf(0, 1), 4);

// a float array takes ints, from memory of its own and from memory it shares
for (const I of [Int8Array, Uint8Array, Uint8ClampedArray, Int16Array, Uint16Array, Int32Array, Uint32Array])
    for (const F of [Float64Array, Float32Array])
        for (let n = 0; n < 20; n++) {
            const src = new I(n);
            for (let i = 0; i < n; i++) src[i] = i * 123456789 - 5;
            const d = new F(n + 3).fill(0.5);
            d.set(src, 2);
            for (let i = 0; i < n; i++) assert(d[i + 2], new F([src[i]])[0]);
            assert(d[0], 0.5); assert(d[1], 0.5); assert(d[n + 2], 0.5);
        }
{
    // the elements stored are those the source had before the first store
    for (const [I, F] of [[Int32Array, Float64Array], [Uint8Array, Float32Array], [Float64Array, Int32Array], [Int16Array, Uint8Array], [Uint8Array, Int16Array], [BigInt64Array, BigUint64Array]])
        for (const at of [0, 8, 16]) {
            const buf = new ArrayBuffer(160), i = new I(buf, at, 8), d = new F(buf, 8, 9);
            for (let k = 0; k < 8; k++) i[k] = I === BigInt64Array ? BigInt(k + 1) : k + 1;
            const from = Array.from(i);
            d.set(i, 1);
            for (let k = 0; k < 8; k++) assert(d[k + 1], from[k]);
        }
}

// the scan of a JSON string stops at each character that ends a plain run
for (let n = 0; n < 40; n++)
    for (const [text, value] of [['\\"', '"'], ["\\\\", "\\"], ["\\u4e2d", "\u4e2d"], ["\u00e9", "\u00e9"], ["\u4e2d", "\u4e2d"], ["\u007f", "\u007f"]]) {
        const x = "x".repeat(n);
        assert(JSON.parse('"' + x + text + x + '"'), x + value + x);
        assert(JSON.parse(JSON.stringify(x + value + x)), x + value + x);
        let e;
        try { JSON.parse('"' + x + "\n" + x + '"'); } catch (err) { e = err; }
        assert(e instanceof SyntaxError);
    }

// fill over elements, holes and a length without elements, with a value that is counted and one that is not
const shape = (a) => { let r = a.length + ":"; for (let i = 0; i < a.length; i++) r += i in a ? (typeof a[i] === "object" ? "o" : String(a[i])) + "," : "-,"; return r; };
for (const v of [0, 1.5, undefined, null, "s", o, "ab".repeat(9)])
    for (const n of [0, 1, 2, 7, 300])
        for (const [from, to] of [[0, n], [1, n], [0, n - 1], [2, 5], [-2, undefined], [5, 2]])
            for (const mk of [() => new Array(n), () => Array.from({ length: n }, (_, i) => "e" + i), () => { const a = [1, , 3, , 5]; a.length = n; return a; }, () => { const a = new Array(n); if (n) a[0] = o; return a; }]) {
                const a = mk(), b = mk(), len = b.length;
                const lo = from < 0 ? Math.max(len + from, 0) : Math.min(from, len), hi = to === undefined ? len : to < 0 ? Math.max(len + to, 0) : Math.min(to, len);
                assert(a.fill(v, from, to), a);
                for (let i = lo; i < hi; i++) b[i] = v;
                assert(shape(a), shape(b));
                a.push(1); assert(a.length, len + 1); assert(a[len], 1);
            }
{
    class Sub extends Array {}
    const a = new Sub(5).fill(3);
    assert(a.join(), "3,3,3,3,3"); assert(a instanceof Sub);
    const fixed = Object.preventExtensions(new Array(3));
    let e; try { fixed.fill(1); } catch (x) { e = x; }
    assert(e instanceof TypeError); assert(shape(fixed), "3:-,-,-,");
    const frozen = Object.freeze([1, 2]); e = undefined; try { frozen.fill(1); } catch (x) { e = x; }
    assert(e instanceof TypeError); assert(shape(frozen), "2:1,2,");
    const seen = [];
    Object.defineProperty(Array.prototype, 1, { set(x) { seen.push(x); }, configurable: true });
    const c = new Array(3).fill(8);
    delete Array.prototype[1];
    assert(String(seen), "8"); assert(shape(c), "3:8,-,8,");
    const cut = [1, 2, 3, 4]; cut.fill(9, 0, { valueOf() { cut.length = 1; return 4; } });
    assert(cut.join(), "9,9,9,9");
}

// numbers of an array go to a typed array as one store each does
const lists = [[], [1], [1, 2, 3, 4, 5], [1.5, 2, -0, NaN, 1e300, -1], [300, -1, 70000, 2147483647, -2147483648], [4294967296.5, 3], [1, "2", 3], [1, , 3], [true, null, undefined], [1, { valueOf() { return 7; } }]];
for (const I of [Int8Array, Uint8Array, Uint8ClampedArray, Int16Array, Uint16Array, Int32Array, Uint32Array, Float32Array, Float64Array])
    for (const l of lists) {
        const want = new I(l.length + 1);
        for (let i = 0; i < l.length; i++) want[i + 1] = l[i];
        const d = new I(l.length + 1);
        d.set(l, 1);
        const n = new I(l), g = I.from(l);
        assert(n.length, l.length); assert(g.length, l.length);
        for (let i = 0; i < l.length; i++) { assert(d[i + 1], want[i + 1]); assert(n[i], want[i + 1]); assert(g[i], want[i + 1]); }
        let e; try { new I(l.length).set(l, 1); } catch (x) { e = x; }
        assert(e instanceof RangeError);
    }

// copies of arrays with counted values in every place: each element is itself, and the copies outlive each other
for (let n = 0; n < 14; n++)
    for (let mask = 0; mask < (n < 7 ? 1 << n : 60); mask++) {
        const a = [];
        for (let i = 0; i < n; i++) a.push((mask * (n < 7 ? 1 : 137)) >> i & 1 ? (i & 1 ? { i } : "s" + i + mask) : [i, i + 0.5, null, undefined, true][i % 5]);
        let c = [a.slice(), [...a], [].concat(a), a.slice(1), ((...r) => r)(...a), Array.prototype.slice.apply(a, [])];
        for (const x of c) {
            const off = x.length === n ? 0 : 1;
            for (let i = 0; i < x.length; i++) assert(x[i], a[i + off]);
        }
        c.length = 0; c = null;
        for (let i = 0; i < n; i++) if (typeof a[i] === "object" && a[i]) assert(a[i].i, i);
    }

// the first character of a class, for every narrow character at every place of a group of sixteen
for (const [re, has] of [[/[0-9]/, (c) => c >= 48 && c <= 57], [/[\x80-\xff]/, (c) => c >= 128], [/[a-fA-F\u007f]/, (c) => (c >= 97 && c <= 102) || (c >= 65 && c <= 70) || c === 127], [/[\0\x10\xf8]/, (c) => c === 0 || c === 16 || c === 248]])
    for (let c = 0; c < 256; c++)
        for (const at of [0, 1, 7, 15, 16, 30, 33]) {
            const text = "~".repeat(at) + String.fromCharCode(c) + "~".repeat(20);
            const m = re.exec(text);
            assert(m ? m.index : -1, has(c) ? at : -1);
        }

// a typed array made from an array takes what the array's iteration gives, also when that is not its elements
{
    const list = [1, 2, 3, 4, 5];
    assert(Float64Array.from(list, (x, i) => x * 2 + i).join(), "2,5,8,11,14");
    const own = [1, 2, 3]; own[Symbol.iterator] = function* () { yield 9; };
    assert(new Float64Array(own).join(), "9"); assert(Uint8Array.from(own).join(), "9");
    const evil = [{ valueOf() { evil[1] = 50; evil.length = 2; return 1; } }, 2, 3];
    assert(new Float64Array(evil).join(), "1,2,3");
    const proto = Object.getPrototypeOf([][Symbol.iterator]()), next = proto.next;
    proto.next = function () { const r = next.call(this); if (!r.done) r.value += 100; return r; };
    const a = new Int32Array(list), b = Int32Array.from(list);
    proto.next = next;
    assert(a.join(), "101,102,103,104,105"); assert(b.join(), "101,102,103,104,105");
    class Big extends Float64Array { constructor(n) { super(typeof n === "number" ? n + 2 : n); } }
    assert(Big.from(list).join(), "1,2,3,4,5,0,0");
}
