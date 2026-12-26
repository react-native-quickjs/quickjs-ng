// Short ways of the engine's own functions give what the long ones do: collections made from arrays, iterators, for-in over arrays,
// copyWithin, split and the search for the start of a match in 16-bit text.
import { assert } from "./assert.js";
const str = (m) => JSON.stringify([...m]);

// a collection from an array
assert(str(new Map([[1, 2], [-0, 3], [NaN, 4], [1, 5]])), "[[1,5],[0,3],[null,4]]");
assert(Object.is([...new Set([-0])][0], 0), true);
assert(str(new Set(["a", "b", "a", 1, 1.0])), '["a","b",1]');
assert(str(new Map([[1, 2, 3]])), "[[1,2]]");
assert(str(new Map([[1], [2, 3]])), "[[1,null],[2,3]]");
assert(str(new Map([{ 0: "k", 1: "v" }])), '[["k","v"]]');
assert(str(new Set([1, , 3])), "[1,null,3]");
for (const [C, v] of [[Map, [1]], [Map, [[1, 2], 3]], [WeakMap, [[1, 2]]], [WeakSet, [1]]]) {
    let e;
    try { new C(v); } catch (x) { e = x; }
    assert(e instanceof TypeError, true);
}
{
    const k = {}, w = new WeakMap([[k, 1], [k, 2]]);
    assert(w.get(k), 2);
    assert(new WeakSet([k]).has(k), true);
}
// an entry whose getter changes the source array
{
    const src = [[1, 1], null, [3, 3], [4, 4]];
    src[1] = { get 0() { src.length = 3; src[2] = [9, 9]; return 2; }, 1: 2 };
    assert(str(new Map(src)), "[[1,1],[2,2],[9,9]]");
    const s2 = [[1, 1], null];
    s2[1] = { get 0() { if (s2.length < 5) s2.push([s2.length, 0]); return "g"; }, 1: 2 };
    assert(str(new Map(s2)), '[[1,1],["g",2],[2,0]]');
    // a getter that replaces `set` or `next` comes too late: both were read before
    const set = Map.prototype.set, s3 = [null, [5, 6]];
    s3[0] = { get 0() { Map.prototype.set = () => { throw Error("late"); }; return 1; }, 1: 2 };
    try { assert(str(new Map(s3)), "[[1,2],[5,6]]"); } finally { Map.prototype.set = set; }
}
// methods of the program are called
function patched(o, k, f, run) {
    const d = Object.getOwnPropertyDescriptor(o, k);
    Object.defineProperty(o, k, { ...d, value: f(d.value) });
    try { return run(); } finally { Object.defineProperty(o, k, d); }
}
{
    let n = 0;
    const count = (g) => function (...a) { n++; return g.apply(this, a); };
    const AI = Object.getPrototypeOf([][Symbol.iterator]());
    patched(Map.prototype, "set", count, () => new Map([[1, 2], [3, 4]])); assert(n, 2);
    patched(Set.prototype, "add", count, () => new Set([1, 2, 3])); assert(n, 5);
    patched(WeakSet.prototype, "add", count, () => new WeakSet([{}])); assert(n, 6);
    patched(WeakMap.prototype, "set", count, () => new WeakMap([[{}, 1]])); assert(n, 7);
    patched(Array.prototype, Symbol.iterator, count, () => new Map([[1, 2]])); assert(n, 8);
    patched(AI, "next", count, () => new Set([1, 2])); assert(n, 11);
    const own = [1, 2]; own[Symbol.iterator] = function* () { yield 7; };
    assert(str(new Set(own)), "[7]");
    class M extends Map { set(k, v) { return super.set(k, v * 2); } }
    assert(str(new M([[1, 2]])), "[[1,4]]");
    assert(str(patched(Map.prototype, "set", () => Set.prototype.add, () => { try { new Map([[1, 2]]); return []; } catch (e) { return [e.name]; } })), '["TypeError"]');
}

// iterators of collections, also when entries go and come meanwhile; hot, so that compiled code runs them
function walk(m) { let s = ""; for (const v of m.values()) s += v + ","; for (const k of m.keys()) s += k + ";"; return s; }
function churn(m) { let s = ""; for (const v of m.values()) { s += v.x; m.delete(v.x); if (v.x < 5) m.set(v.x + 10, { x: v.x + 10 }); } return s; }
for (let i = 0; i < 3000; i++) {
    assert(walk(new Map([[1, "a"], [2, "b"]])), "a,b,1;2;");
    assert(walk(new Set([3, 4])), "3,4,3;4;");
    const m = new Map(); for (let j = 3; j < 7; j++) m.set(j, { x: j });
    assert(churn(m), "34561314"); assert(m.size, 0);
}
{
    const it = new Map([[1, 2]]).entries(); it.extra = 1; it.more = 2; it.third = 3;
    assert(it.next().value.join(), "1,2"); assert(it.next().done, true); assert(it.next().done, true);
    assert(it.extra + it.more + it.third, 6);
    const b = new ArrayBuffer(8); for (let i = 0; i < 9; i++) b["p" + i] = i;
    const t = new Uint8Array(b); for (let i = 0; i < 9; i++) t["p" + i] = i;
    assert(b.p8 + t.p0 + t.p7, 15); assert(Object.keys(t).length, 17);
}

// for-in over arrays
function names(a, f) { let s = ""; for (const k in a) { s += typeof k === "string" ? k + "," : "?"; if (f) f(a, k); } return s; }
for (let i = 0; i < 3000; i++) {
    assert(names([]), ""); assert(names([5, 6, 7]), "0,1,2,"); assert(names([5, , 7]), "0,2,");
    assert(names([1, 2, 3, 4], (a, k) => { if (k === "1") a.length = 2; }), "0,1,");
    assert(names([1, 2, 3], (a, k) => { if (k === "0") delete a[1]; }), "0,2,");
    assert(names([1, 2], (a) => { if (a.length < 9) a.push(0); }), "0,1,");
}
{
    const a = [1, 2]; a.x = 1; assert(names(a), "0,1,x,");
    Array.prototype.zz = 1; try { assert(names([1]), "0,zz,"); assert(names([]), "zz,"); } finally { delete Array.prototype.zz; }
    assert(names([1]), "0,");
    Object.prototype[3] = 1; try { assert(names([1]), "0,3,"); } finally { delete Object.prototype[3]; }
    const p = [1]; Object.setPrototypeOf(p, new Proxy([], { ownKeys() { return ["length", "q"]; }, getOwnPropertyDescriptor(t, k) { return k === "q" ? { value: 1, enumerable: true, configurable: true } : Reflect.getOwnPropertyDescriptor(t, k); } }));
    assert(names(p), "0,q,");
    const big = names(Array(700).fill(0)); assert(big.length, 10 * 2 + 90 * 3 + 600 * 4);
}

// the keys of long arrays
for (const n of [32, 33, 1500]) {
    const a = Array(n).fill(1), k = Object.keys(a);
    assert(k.length, n); assert(k.every((x, i) => x === String(i)), true); k.push("z"); assert(k[n] + k.length, "z" + (n + 1));
    delete a[5]; assert(Object.keys(a).length, n - 1); a.x = 1; assert(Object.keys(a)[n - 1], "x");
}

// copyWithin
{
    const n = (k) => Array.from({ length: k }, (_, i) => i), o = n(200).map((i) => ({ i }));
    for (const [to, from, end] of [[0, 50, 150], [50, 0, 150], [10, 11, 200], [11, 10, 200], [0, 0, 200], [199, 0, 200]]) {
        const want = n(200); want.slice(from, end).forEach((v, i) => { if (to + i < 200) want[to + i] = v; });
        assert(n(200).copyWithin(to, from, end).join(), want.join());
        assert(n(200).map((v) => v + 0.5).copyWithin(to, from, end).join(), want.map((v) => v + 0.5).join());
        assert(o.slice().copyWithin(to, from, end).map((v) => v.i).join(), want.join());
        const mix = n(200); mix[120] = "120"; assert(mix.copyWithin(to, from, end).join(), want.join());
    }
}

// split
{
    const s = "abc\u00e9".repeat(200), w = "a\u3042\ud83d\ude00".repeat(200);
    assert(s.split("").join(""), s); assert(s.split("").length, 800); assert(s.split("", 3).join("-"), "a-b-c");
    assert(w.split("").join(""), w); assert(w.split("").length, 800); assert(w.split("")[2], "\ud83d");
    const a = s.split(""); a.push(1); assert(a.length, 801);
}

// where a match can start in 16-bit text
{
    const at = (re, s) => { const m = re.exec(s); return m ? m.index + ":" + m[0].length : "-"; };
    const heart = "\u2764", smile = "\ud83d\ude00", pad = "xy 12 \u3042".repeat(40);
    const list = (re, s) => [...s.matchAll(re)].map((m) => m.index + ":" + m[0].length).join();
    assert(at(/.{3}[\u2615]/, pad + "\u2615"), (pad.length - 3) + ":4");
    assert(at(/.{3}[\u2615]/, "ab\u2615\ncd\u2615efg\u2615"), "7:4".replace("7", "7"));
    assert(at(/(?:ab){2}\u2615/, "ab\u2615ababab\u2615"), "5:5");
    assert(at(/(?:a|bcd){2}\u2615/, "zzbcdbcd\u2615"), "2:7");
    assert(at(/(?:(?:a.){2}b){2}\u2615/, "--a1a2ba3a4b\u2615"), "2:11");
    assert(at(/x{70}\u2615/, "x".repeat(80) + "\u2615"), "10:71");
    assert(at(/[0-9]\uFE0F?\u20E3|\xA9/, pad + "3\u20e3"), pad.length + ":2");
    assert(at(/[0-9]\uFE0F?\u20E3|\xA9/, pad + "\xa9"), pad.length + ":1");
    assert(at(/[0-9]\uFE0F?\u20E3|\xA9/, pad + "3"), "-");
    assert(at(/[0-9]b|7$/, "\u3042 1a 7"), "5:1");
    assert(at(/[0-9]b|7$/, "\u3042 1a 7b"), "5:2");
    assert(at(/1(?=x)y?|z/, "\u3042 1 1x"), "4:1");
    assert(at(/1\b|2[a-c]/, "\u30422d1 "), "3:1");
    for (const f of ["u", "v"]) {
        const re = (p, g = "") => new RegExp(p, f + g);
        assert(at(re("\\p{Emoji_Presentation}"), pad + smile), pad.length + ":2");
        assert(at(re("[\\ude00]"), smile), "-");
        assert(at(re("[\\ude00]"), smile + "\ude00"), "2:1");
        assert(at(re("[\\ud83d]"), smile + "\ud83d"), "2:1");
        assert(at(re("[^a]"), "a" + smile), "1:2");
        assert(at(re("[\\u{1F600}-\\u{1F64F}]|\\u2764"), "ab\ud83c\udf00" + heart), "4:1");
        const r = re("[\\ude00\\u{1F600}]", "g"); r.lastIndex = 1; assert(r.exec(smile).index, 0);
        const q = re("[\\ude00]", "g"); q.lastIndex = 1; assert(q.exec(smile + "\ude00").index, 2);
        assert(list(re("[0-9]\\u{1F600}|a", "g"), "1" + smile + "2 a3" + smile), "0:3,5:1,6:3");
        assert(list(re("(?:)", "g"), smile + "\u3042"), "0:0,2:0,3:0");
        assert(at(re("K", "i"), "\u3042\u212a"), "1:1");
    }
    assert(list(/\p{RGI_Emoji}/gv, "1 1\ufe0f\u20e3 " + smile + " \u2764\ufe0f 5"), "2:3,6:2,9:2");
}
