/* Methods and other names of typed arrays come from a cache that goes by the shape; names that are numbers are never looked for further up. */
function same(a, b, what) { if (!Object.is(a, b)) throw Error(what + ": " + String(a) + " and not " + String(b)); }
const TA = Object.getPrototypeOf(Uint8Array.prototype), kinds = [Uint8Array, Int16Array, Float32Array, Float64Array, Uint8ClampedArray, BigInt64Array];
function inf(o) { return o.Infinity; } function nan(o) { return o.NaN; } function neg(o) { return o["-1"]; } function half(o) { return o["1.5"]; } function word(o) { return o.Item; }
function put(o, v) { o.Infinity = v; return o.Infinity; }
TA.Infinity = "up"; TA.NaN = "up"; TA["-1"] = "up"; TA["1.5"] = "up"; TA.Item = "item";
for (let i = 0; i < 400; i++) {
    const K = kinds[i % 5], t = new K(8), o = Object.create(K.prototype);       /* both have one shape */
    for (const f of [inf, nan, neg, half]) { same(f(o), "up", f.name + " of an object"); same(f(t), undefined, f.name + " of a typed array"); }
    same(word(o), "item", "a name of an object"); same(word(t), "item", "a name of a typed array");
    same(put(t, 1), undefined, "a number set"); same(Object.keys(t).length, 8, "no property was made");
    t.set([1, 2, 3], 2); same(t.subarray(2, 5).join(), "1,2,3", "set and subarray"); same(t.fill(7).at(-1), 7, "fill and at");
    same(t.length, 8, "length"); same(t.byteLength, 8 * K.BYTES_PER_ELEMENT, "byteLength"); same(t.nothing, undefined, "an absent name");
    t.own = i; same(t.own, i, "a property of its own"); same(t.subarray(1).own, undefined, "the next one has none");
}
delete TA.Infinity; delete TA.NaN; delete TA["-1"]; delete TA["1.5"]; delete TA.Item;
function call(t) { return t.set([9]); }
for (let i = 0; i < 300; i++) call(new Uint8Array(2));
const set = TA.set; TA.set = function () { return "mine"; }; same(call(new Uint8Array(2)), "mine", "a changed method"); TA.set = set;
const own = new Uint8Array(2); own.set = () => "own"; same(call(own), "own", "a method of its own"); same(call(new Uint8Array(2)), undefined, "the engine's again");
Object.setPrototypeOf(own, null); delete own.set; let threw = false; try { call(own); } catch { threw = true; } same(threw, true, "no prototype");
class Sub extends Uint8Array { set() { return "sub"; } } same(call(new Sub(2)), "sub", "a subclass");
/* half precision */
if (typeof Float16Array !== "undefined") {
    const f = new Float16Array(1), v = new DataView(f.buffer);
    const rt = (x) => { f[0] = x; return f[0]; };
    for (const [a, b] of [[0, 0], [-0, -0], [1.5, 1.5], [65504, 65504], [65519.99, 65504], [65520, Infinity], [-65520, -Infinity], [1e300, Infinity], [2 ** -24, 2 ** -24],
        [2 ** -25, 0], [-(2 ** -25), -0], [2 ** -25 * 1.0000001, 2 ** -24], [1 + 2 ** -11, 1], [1 + 3 * 2 ** -11, 1 + 2 ** -9], [2 ** -14 - 2 ** -26, 2 ** -14], [5e-324, 0], [NaN, NaN], [Infinity, Infinity], [0.1, 0.0999755859375]]) {
        same(rt(a), b, "as half precision " + a); v.setFloat16(0, a, true); same(v.getFloat16(0, true), b, "in a view " + a); same(Math.f16round(a), b, "f16round " + a);
    }
}
