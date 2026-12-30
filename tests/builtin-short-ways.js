/* Builtins that answer the usual cases directly: what they give is the same as on the long way, also when a program changes what they rely on. */
function same(a, b, what) {
    if (!Object.is(a, b))
        throw Error(what + ": got " + String(a) + ", expected " + String(b));
}
const tag = v => Object.prototype.toString.call(v);

function stringify() {
    same(JSON.stringify({ a: 1, b: "x", c: [1, "y", null, undefined, () => 1], d: undefined, e: { f: true } }),
        '{"a":1,"b":"x","c":[1,"y",null,null,null],"e":{"f":true}}', "nested");
    same(JSON.stringify({ a: { toJSON(k) { return "<" + k + ">"; } }, b: [{ toJSON(k) { return typeof k + k; } }] }), '{"a":"<a>","b":["string0"]}', "toJSON");
    const holders = [];
    JSON.stringify({ a: [5] }, function (k, v) { holders.push(k + ":" + tag(this)); return v; });
    same(holders.join(), ":[object Object],a:[object Object],0:[object Array]", "replacer's receivers");
    same(JSON.stringify({ b: 1, a: { b: 2, c: 3 } }, ["a", "b"]), '{"a":{"b":2},"b":1}', "list of names");
    same(JSON.stringify({ a: [1, { b: 2 }] }, null, 2), '{\n  "a": [\n    1,\n    {\n      "b": 2\n    }\n  ]\n}', "indented");
    const shrinks = [{ toJSON() { shrinks.length = 2; return 0; } }, 1, 2, 3];
    same(JSON.stringify(shrinks), "[0,1,null,null]", "an array that shrinks meanwhile");
    const o = { a: { toJSON() { delete o.b; o.c = 9; return 1; } }, b: 2 };
    same(JSON.stringify(o), '{"a":1}', "an object that changes meanwhile");
    same(JSON.stringify("\ud800\u2028\"\\\n\u0001é"), '"\\ud800\u2028\\"\\\\\\n\\u0001é"', "escapes");
    const ring = {}; ring.r = [ring];
    let e; try { JSON.stringify(ring); } catch (x) { e = x; }
    same(e instanceof TypeError, true, "a ring");
    let deep = 1, text = "1";
    for (let i = 0; i < 40; i++) { deep = i & 1 ? [deep] : { k: deep }; text = i & 1 ? "[" + text + "]" : '{"k":' + text + "}"; }
    same(JSON.stringify(deep), text, "deep");
    for (const n of [1, 900, 959, 960, 961, 5000]) {
        same(JSON.stringify("a".repeat(n)), '"' + "a".repeat(n) + '"', "a text of " + n);
        same(JSON.stringify("a".repeat(n) + "\u1234"), '"' + "a".repeat(n) + '\u1234"', "a wide text of " + n);
    }
    /* one inside another uses its own memory */
    same(JSON.stringify({ a: { toJSON() { return JSON.stringify({ z: [1, 2] }); } }, b: "q" }), '{"a":"{\\"z\\":[1,2]}","b":"q"}', "one inside another");
}

function parse() {
    for (let i = 0; i < 50; i++) {
        const a = JSON.parse('{"id":' + i + ',"n":"x","in":{"k":[1,{"id":2,"q":3}]}}'), b = JSON.parse('{"n":1,"id":2,"other":{"z":1}}');
        same(Object.keys(a).join() + a.id + a.in.k[1].q, "id,n,in" + i + "3", "first kind");
        same(Object.keys(b).join() + b.other.z, "n,id,other1", "second kind");
    }
    for (let i = 0; i < 20; i++) {
        let t = "{", k = [];
        for (let j = 0; j <= i * 4; j++) { t += (j ? "," : "") + '"p' + j + '":' + j; k.push("p" + j); }
        const o = JSON.parse("[" + t + "}," + t + "}]");
        same(Object.keys(o[1]).join(), k.join(), "many fields");
        same(o[1]["p" + i], i, "a value among many");
    }
    let calls = 0;
    const r = JSON.parse('{"a":{"x":1},"b":{"x":2}}', function (k, v) { if (k === "x") { calls++; return JSON.parse('{"y":' + v + "}"); } return v; });
    same(r.b.x.y + calls, 4, "one inside another's reviver");
    same(Object.getOwnPropertyDescriptor(JSON.parse('{"__proto__":1}'), "__proto__").value, 1, "a field named __proto__");
    same(JSON.parse('{"a":1,"a":2}').a, 2, "the same field twice");
    for (const bad of ['{"a":1', '{"a" 1}', '[1,]', '{"a":1}x', ""]) {
        let e; try { JSON.parse(bad); } catch (x) { e = x; }
        same(e instanceof SyntaxError, true, bad);
        same(JSON.parse('{"a":1}').a, 1, "after an error");
    }
}

function tags() {
    class A { } class B { get [Symbol.toStringTag]() { return "Bee"; } }
    const list = [[], {}, () => 1, new Date(0), /x/, Error("x"), 1, "s", true, null, undefined, new Map(), Promise.resolve(), new Uint8Array(1), new A(), new B(), Symbol.iterator, 1n];
    const names = "Array,Object,Function,Date,RegExp,Error,Number,String,Boolean,Null,Undefined,Map,Promise,Uint8Array,Object,Bee,Symbol,BigInt";
    for (let i = 0; i < 3; i++)
        same(list.map(tag).join(), names.split(",").map(n => "[object " + n + "]").join(), "tags");
    const m = new Map();
    const own = v => Object.defineProperty(m, Symbol.toStringTag, { value: v, configurable: true });
    own("Mine"); same(tag(m), "[object Mine]", "own tag");
    own(5); same(tag(m), "[object Object]", "a tag that is no text");
    A.prototype[Symbol.toStringTag] = "Late"; same(tag(new A()), "[object Late]", "a tag added later");
    delete A.prototype[Symbol.toStringTag]; same(tag(new A()), "[object Object]", "a tag taken away");
    Array.prototype[Symbol.toStringTag] = "Arr"; same(tag([]), "[object Arr]", "a tag for all arrays");
    delete Array.prototype[Symbol.toStringTag]; same(tag([]), "[object Array]", "and without it");
    for (let i = 0; i < 40; i++) same(tag({ [Symbol.toStringTag]: "T" + i }), "[object T" + i + "]", "many tags");
    same(tag(new Proxy([], {})), "[object Array]", "a proxy");
}

function maps() {
    for (let n = 0; n < 40; n++) {
        const s = new Set(), m = new Map();
        for (let i = 0; i < n; i++) { s.add("k" + i); m.set(i, { i }); }
        for (let i = 0; i < n; i += 3) { same(s.delete("k" + i), true, "delete"); m.delete(i); }
        for (let i = 0; i < n; i += 6) { s.add("k" + i); m.set(i, { i }); }
        const want = []; for (let i = 0; i < n; i++) if (i % 3) want.push(i); for (let i = 0; i < n; i += 6) want.push(i);
        same([...s].join(), want.map(i => "k" + i).join(), "a set's order");
        same([...m.keys()].join(), want.join(), "a map's order");
        same([...m.values()].map(v => v.i).join(), want.join(), "a map's values");
        same(s.size, want.length, "size");
        s.clear(); m.clear(); same(s.size + m.size, 0, "empty");
        s.add(1); same([...s].join(), "1", "after clear");
    }
    const s = new Set([1, 2, 3]), seen = [];
    for (const v of s) { seen.push(v); if (v === 1) { s.delete(1); s.delete(2); s.add(4); } if (v === 4) s.add(1); }
    same(seen.join(), "1,3,4,1", "changes during a loop");
    /* an iterator outlives its set and stands on an entry that is gone */
    let it = (() => { const t = new Set(["a", "b"]), i = t.values(); i.next(); t.delete("a"); t.add("c"); return i; })();
    if (typeof gc === "function") gc();
    same([...it].join(), "b,c", "an iterator on a deleted entry");
    same(Array.from(new Set([3, 1, 3])).join(), "3,1", "Array.from a set");
    same(JSON.stringify(Array.from(new Map([[1, 2], [3, 4]]))), "[[1,2],[3,4]]", "Array.from a map");
    same(Array.from(new Set([1, 2]), x => x * 2).join(), "2,4", "Array.from with a function");
    class S2 extends Set { *[Symbol.iterator]() { yield "own"; } }
    same(Array.from(new S2([1])).join() + new S2([1]).size, "own1", "a subclass with its own iterator");
    same(new S2() instanceof S2 && Object.getPrototypeOf(new S2()) === S2.prototype, true, "a subclass's prototype");
    same(Object.getPrototypeOf(Reflect.construct(Map, [], Array)), Array.prototype, "another new.target");
}

function loops(s, m) {
    let r = "";
    for (const v of s) r += v;
    for (const [k, v] of m) r += k + v;
    for (const v of m.values()) r += v;
    return r;
}

function changed_iterators() {
    const s = new Set([1, 2]), m = new Map([["3", "4"]]);
    for (let i = 0; i < 300; i++) same(loops(s, m), "12344", "loops");
    const sp = Object.getPrototypeOf(new Set().values()), was = sp.next;
    let count = 0;
    sp.next = function () { count++; return was.call(this); };
    same(loops(s, m) + count, "123443", "a changed next");
    same(Array.from(s).join() + count, "1,26", "Array.from with a changed next");
    sp.next = was;
    same(loops(s, m) + count, "123446", "the old one again");
    const own = Set.prototype[Symbol.iterator];
    Set.prototype[Symbol.iterator] = function* () { yield "z"; };
    same(loops(s, m) + Array.from(s), "z344z", "a changed iterator");
    Set.prototype[Symbol.iterator] = own;
    same(loops(s, m), "12344", "all as before");
}

function generators() {
    function* g(n) { for (let i = 0; i < n; i++) yield i; return "end"; }
    const run = n => { let t = 0; for (const v of g(n)) t += v; return t; };
    for (let i = 0; i < 300; i++) same(run(5), 10, "a generator");
    const gp = Object.getPrototypeOf(g.prototype), was = gp.next;
    let count = 0;
    gp.next = function (v) { count++; return was.call(this, v); };
    same(run(3) + count, 7, "a changed next");
    gp.next = was;
    same(run(3) + count, 7, "the old one again");
}

function objects() {
    const sym = Symbol("s"), o = { a: 1, get b() { return 2; }, [sym]: 3, 7: "seven" };
    const show = d => d && Object.keys(d).map(k => k + "=" + (typeof d[k] === "function" ? "f" : String(d[k]))).join();
    for (let i = 0; i < 3; i++) {
        same(show(Object.getOwnPropertyDescriptor(o, "a")), "value=1,writable=true,enumerable=true,configurable=true", "a field");
        same(show(Object.getOwnPropertyDescriptor(o, "b")), "get=f,set=undefined,enumerable=true,configurable=true", "a getter");
        same(show(Object.getOwnPropertyDescriptor(o, sym)), "value=3,writable=true,enumerable=true,configurable=true", "a symbol");
        same(show(Object.getOwnPropertyDescriptor(o, 7)), "value=seven,writable=true,enumerable=true,configurable=true", "an index");
        same(show(Object.getOwnPropertyDescriptor(Object.freeze({ q: 1 }), "q")), "value=1,writable=false,enumerable=true,configurable=false", "frozen");
        same(Object.getOwnPropertyDescriptor(o, "none"), undefined, "none");
        same(Object.getOwnPropertyDescriptor("xy", "length").value, 2, "of a text");
        same(typeof Object.getOwnPropertyDescriptor(Math, "abs").value, "function", "a builtin that nobody read yet");
    }
    const d = Object.getOwnPropertyDescriptor(o, "a"); d.value = 5; d.more = 1;
    same(o.a + Object.keys(Object.getOwnPropertyDescriptor(o, "a")).length, 5, "each its own object");
    const e = { x: 1, get y() { delete this.z; return 2; }, z: 3, w: 4 };
    same(JSON.stringify(Object.entries(e)), '[["x",1],["y",2],["w",4]]', "entries that change");
    const p = { x: 1 }; Object.defineProperty(p, "h", { value: 1, enumerable: false }); p.t = 2;
    same(JSON.stringify(Object.entries(p)) + JSON.stringify(Object.entries(p)), '[["x",1],["t",2]]'.repeat(2), "hidden fields");
}

function texts() {
    const s = "abcabc", w = "ab\u1234abc";
    const cases = [["a"], ["c", 3], ["a", -5], ["a", 1], ["", 3], ["", 99], ["abcabcd"], ["c", 6], ["c", NaN], ["c", 2.9], ["c", Infinity], ["\u1234"], ["bc", 2], [undefined]];
    same(cases.map(c => s.indexOf(...c)).join(), "0,5,0,3,3,6,-1,-1,2,2,-1,-1,4,-1", "indexOf");
    same(["\u1234", "abc", "z", "\u1234a"].map(c => w.indexOf(c)).join(), "2,3,-1,2", "indexOf in a wide text");
    same("undefined".indexOf(), 0, "indexOf without an argument");
    const nums = [["12"], ["  12"], ["-12"], ["+7"], ["0x1f"], ["12px"], ["999999999"], ["1234567890"], ["99999999999999999999"], [""], ["-0"], ["08"], ["11", 2], ["z", 36], ["12", 10], ["12", 37],
        ["1\u1234"], [5.9], [null], ["\u00a05"], ["-"], ["0x"], ["12e3"]];
    const want = [12, 12, -12, 7, 31, 12, 999999999, 1234567890, 100000000000000000000, NaN, -0, 8, 3, 35, 12, NaN, 1, 5, NaN, 5, NaN, NaN, 12];
    nums.forEach((c, i) => same(parseInt(...c), want[i], "parseInt " + c.join()));
    const join = (a, b) => a + b;
    for (let i = 0; i < 300; i++) join("x" + i, i);
    for (const n of [0, 7, -1, 10, 99, -100, 2147483647, -2147483648]) {
        same(join("a", n), "a" + String(n), "text and number"); same(join(n, "a"), String(n) + "a", "number and text");
        same(join("", n), String(n), "empty text and number"); same(join("\u1234", n), "\u1234" + String(n), "wide text and number");
        same(join("b".repeat(300), n).length, 300 + String(n).length, "long text and number"); same(join(n, "b".repeat(300)), String(n) + "b".repeat(300), "number and long text");
    }
    same(join("a", -0), "a0", "minus zero"); same(join("a", 1.5), "a1.5", "a fraction");
}

/* `next` of these is a builtin that the program has not read when the first loop runs */
function first() { let t = 0; for (const v of new Set([1, 2])) t += v; return t; }
same(first(), 3, "the first loop");
for (let i = 0; i < 60; i++) { stringify(); parse(); tags(); maps(); generators(); objects(); texts(); }
changed_iterators(); maps(); stringify();
