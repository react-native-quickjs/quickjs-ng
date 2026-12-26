// A frozen array keeps its elements in one block (js_array_is_frozen). Whatever a program does with it gives what it gives for an array whose
// elements were each made read-only with Object.defineProperty, which are ordinary properties.

function show(v, d = 0) {
    if (typeof v === "string") return JSON.stringify(v);
    if (typeof v === "symbol" || typeof v === "function") return String(v).slice(0, 40);
    if (Object.is(v, -0)) return "-0";
    if (v === null || typeof v !== "object") return String(v);
    if (d > 2) return "...";
    if (v instanceof Error) return v.name + ": " + v.message;
    return Object.prototype.toString.call(v) + (Object.isExtensible(v) ? "" : "!") + "{" + Reflect.ownKeys(v).map(k => {
        const p = Object.getOwnPropertyDescriptor(v, k);
        return String(k) + (p.writable ? "w" : "") + (p.enumerable ? "e" : "") + (p.configurable ? "c" : "") + ":" + ("value" in p ? show(p.value, d + 1) : "accessor");
    }).join() + "}";
}
function slowly(a) {
    for (const k of Reflect.ownKeys(a))
        Object.defineProperty(a, k, "value" in Object.getOwnPropertyDescriptor(a, k) ? { writable: false, configurable: false } : { configurable: false });
    return Object.preventExtensions(a);
}
const obj = { name: "held" }, sym = Symbol("s");
class Sub extends Array { twice() { return this.length * 2; } }
function extra(a) { a.note = "n"; a[sym] = 1; Object.defineProperty(a, "acc", { get() { return this.length; }, configurable: true, enumerable: true }); return a; }
const makers = {
    empty: () => [], one: () => [7], ints: () => [3, 1, 2, 3], doubles: () => [1.5, -0, NaN, 2.5], strings: () => ["b", "a", "c" + 1],
    mixed: () => [obj, null, undefined, true, "x", 10n, [1, [2]]], long: () => Array.from({ length: 100 }, (_, i) => "s" + i),
    grown: () => { const a = []; for (let i = 0; i < 40; i++) a.push(i); a.length = 9; return a; },
    holey: () => [1, , 3], filled: () => { const a = [1, , 3]; a[1] = 2; return a; }, trailing: () => { const a = [1, 2]; a.length = 5; return a; },
    sub: () => Sub.of(4, 5, 6), extra: () => extra([1, 2, 3]), noproto: () => Object.setPrototypeOf([1, 2], null),
    sparse: () => { const a = [1]; a[5000000] = 2; return a; }, spliced: () => [1, 2, 3, 4, 5].splice(1, 3),
};
const undef = Object.freeze([]);
const ops = {
    itself: a => a, keys: a => Object.keys(a), entries: a => Object.entries(a), own: a => Reflect.ownKeys(a), names: a => Object.getOwnPropertyNames(a),
    descriptors: a => Object.getOwnPropertyDescriptors(a), frozen: a => [Object.isFrozen(a), Object.isSealed(a), Object.isExtensible(a)],
    forin: a => { const r = []; for (const k in a) r.push(k); return r; }, forof: a => { const r = []; for (const v of a) r.push(v); return r; },
    index: a => { const r = []; for (let i = -1; i < a.length + 1 && i < 200; i++) r.push(a[i]); return r; },
    text: a => [a["0"], a["1"], a["01"], a["-0"], a[1.5], a["4294967295"]], has: a => [0 in a, 1 in a, 99 in a, "length" in a, Reflect.has(a, 2), "toString" in a],
    hasOwn: a => [Object.hasOwn(a, 0), Object.hasOwn(a, "1"), Object.hasOwn(a, 1000), Object.prototype.propertyIsEnumerable.call(a, 0)],
    set: a => { a[0] = 9; return a; }, setStrict: a => { "use strict"; a[0] = 9; }, setEnd: a => { a[a.length] = 9; return a; }, setEndStrict: a => { "use strict"; a[a.length] = 9; },
    setText: a => { "use strict"; a["1"] = 9; }, reflectSet: a => [Reflect.set(a, 0, 5), Reflect.set(a, 0, a[0]), Reflect.set(a, 77, 5), Reflect.set(a, "length", 0)],
    receiver: a => { const o = {}; return [Reflect.set(a, 0, 5, o), o, Reflect.set({}, 0, 5, a)]; }, inc: a => { a[0]++; return a; }, compound: a => { "use strict"; a[0] += 1; },
    length: a => { a.length = 0; return a.length; }, lengthStrict: a => { "use strict"; a.length = 0; }, lengthSame: a => { "use strict"; a.length = a.length; },
    name: a => { a.other = 1; return a.other; }, nameStrict: a => { "use strict"; a.other = 1; },
    del: a => [delete a[0], delete a[50], delete a.length, a], delStrict: a => { "use strict"; delete a[0]; }, delText: a => Reflect.deleteProperty(a, "1"),
    defSame: a => Object.defineProperty(a, 0, { value: a[0] }), defAll: a => Object.defineProperty(a, 0, { value: a[0], writable: false, enumerable: true, configurable: false }),
    defEmpty: a => Object.defineProperty(a, 0, {}), defValue: a => Object.defineProperty(a, 0, { value: "other" }), defWritable: a => Object.defineProperty(a, 0, { writable: true }),
    defConfigurable: a => Object.defineProperty(a, 0, { configurable: true }), defHidden: a => Object.defineProperty(a, 0, { enumerable: false }),
    defGet: a => Object.defineProperty(a, 0, { get() { return 1; } }), defNew: a => Object.defineProperty(a, 200, { value: 1 }), defReflect: a => [Reflect.defineProperty(a, 0, { value: 8 }), Reflect.defineProperty(a, 1, { value: a[1] })],
    defZeros: a => [Reflect.defineProperty(a, 1, { value: 0 }), Reflect.defineProperty(a, 1, { value: -0 }), Reflect.defineProperty(a, 2, { value: NaN })],
    again: a => Object.freeze(a), seal: a => Object.seal(a), prevent: a => Object.preventExtensions(a), proto: a => { "use strict"; Object.setPrototypeOf(a, {}); },
    spread: a => [...a], spreadMany: a => [0, ...a, ...a], spreadObject: a => ({ ...a }), assign: a => Object.assign({}, a), assignTo: a => Object.assign(a, [a[0]]), call: a => Math.max(...a), args: a => (function () { return arguments.length; })(...a),
    apply: a => String.fromCharCode.apply(null, a), applyLen: a => (function () { return [].slice.call(arguments); }).apply(null, a), destructure: a => { const [x, , y = 5, ...z] = a; return [x, y, z]; },
    slice: a => [a.slice(), a.slice(1), a.slice(-2, -1), a.slice(5)], concat: a => [a.concat(), a.concat(a, 1), [0].concat(a, [a])], from: a => Array.from(a), fromMap: a => Array.from(a, String), of: a => Array.of(...a),
    map: a => a.map((x, i, t) => [typeof x, i, t === a]), forEach: a => { const r = []; a.forEach((x, i) => r.push(x, i)); return r; }, filter: a => a.filter((x, i) => i % 2 == 0), reduce: a => a.reduce((s, x) => s + typeof x, ""), right: a => a.reduceRight((s, x) => s + typeof x, ""),
    some: a => [a.some(x => x === 3), a.every(x => x), a.find(x => x === 3), a.findIndex(x => x === 3), a.findLast(x => x), a.findLastIndex(x => !x)],
    search: a => [a.indexOf(3), a.lastIndexOf(3), a.includes(3), a.includes(NaN), a.includes(undefined), a.indexOf("a"), a.indexOf(1, 1), a.at(-1), a.at(0)], join: a => [a.filter(x => typeof x !== "bigint").join("-"), String(a), a.toLocaleString()],
    json: a => JSON.stringify(a.filter(x => typeof x !== "bigint")), json2: a => JSON.stringify({ a }), flat: a => [a.flat(), [a, [a]].flat(2)], flatMap: a => a.flatMap(x => [x, x]),
    iterators: a => [[...a.keys()], [...a.values()], [...a.entries()]], sorted: a => a.toSorted(), sortedBy: a => a.toSorted((x, y) => (x > y) - (x < y)), reversed: a => a.toReversed(), spliced: a => a.toSpliced(1, 1, "new"), with: a => a.with(0, "new"),
    push: a => a.push(1), pushNone: a => a.push(), pop: a => a.pop(), shift: a => a.shift(), unshift: a => a.unshift(1), splice: a => a.splice(0, 1), spliceNone: a => a.splice(0, 0), sort: a => a.sort(), reverse: a => a.reverse(), fill: a => a.fill(0), copyWithin: a => a.copyWithin(0, 1),
    after: a => { for (const f of [() => a.push(1), () => a.pop(), () => a.shift(), () => a.sort(), () => a.fill(5), () => a.reverse(), () => a.splice(0, 2), () => a.unshift(4)]) try { f(); } catch { } return a; },
    typed: a => new Float64Array(a.filter(x => typeof x === "number")), typedOf: a => new Int32Array(a), typedSet: a => { const t = new Float64Array(200); t.set(a); return t[1]; }, set2: a => new Set(a), map2: a => new Map([a, a]), date: a => Object.fromEntries([a]), promise: a => { const p = Promise.all(a); p.catch(() => {}); return p instanceof Promise; },
    child: a => { const o = Object.create(a); const r = [o[0], 0 in o, Object.keys(o)]; o[0] = 5; r.push(o[0]); try { (function () { "use strict"; o[1] = 6; })(); } catch (e) { r.push(e); } o[100] = 1; r.push(Object.keys(o)); for (const k in o) r.push(k); return r; },
    childArray: a => { const o = Object.setPrototypeOf([, 5], a); const r = [o[0], o[1], o[2], 2 in o, o.slice ? o.slice() : 0]; o[0] = 1; o[2] = 1; r.push(o[0], o[2], o.length); return r; },
    proxy: a => { const p = new Proxy(a, {}); const r = [p[0], Reflect.ownKeys(p), Object.isFrozen(p), Array.isArray(p), [...p], Reflect.set(p, 0, 1), delete p[0]]; r.push(Object.getOwnPropertyDescriptor(p, 0)); return r; },
    liar: a => new Proxy(a, { get: () => "lie" })[0], liarHas: a => 0 in new Proxy(a, { has: () => false }), liarKeys: a => Reflect.ownKeys(new Proxy(a, { ownKeys: () => ["length"] })), freezeProxy: a => Object.isFrozen(Object.freeze(new Proxy(a, {}))),
    twice: a => a.twice(), species: a => a.map(x => x) instanceof Sub, tag: a => String.raw({ raw: a }, 1, 2), regexp: a => "abc".replace(/b/, () => a[0]),
    many: a => { let n = 0; for (let k = 0; k < 300; k++) for (let i = 0; i < a.length && i < 20; i++) { if (a[i] === 3) n++; try { a[i] = k; } catch { } } return [n, a]; },
};
function result(f, a) {
    try { return show(f(a)); } catch (e) { return "throws " + show(e); }
}
let n = 0;
for (const m in makers) {
    for (const o in ops) {
        if (m === "sparse" && !/^(itself|keys|own|frozen|forin|text|has|hasOwn|set|setStrict|del|def|again|seal|push|child$)/.test(o)) continue;
        const got = result(ops[o], Object.freeze(makers[m]())), want = result(ops[o], slowly(makers[m]()));
        if (got !== want) throw new Error("frozen-arrays: " + o + " of " + m + "\n got " + got + "\nwant " + want);
        n++;
    }
}
function check(c, what) { if (!c) throw new Error("frozen-arrays: " + what); }

// changes of the array while it is walked: the freeze comes in the middle
for (const [what, walk] of Object.entries({
    forof: (a, f) => { const r = []; for (const v of a) { r.push(v); if (v === 2) f(a); } return r; }, map: (a, f) => a.map(v => { if (v === 2) f(a); return v; }),
    forin: (a, f) => { const r = []; for (const k in a) { r.push(k); if (k === "1") f(a); } return r; }, forEach: (a, f) => { const r = []; a.forEach(v => { r.push(v); if (v === 2) f(a); }); return r; },
    push: (a, f) => { const r = []; for (let i = 0; i < 8; i++) { if (i === 4) f(a); try { a[i] = i; a.push(i); } catch (e) { r.push(e.name); } } return [r, a]; }, sort: (a, f) => { try { a.sort((x, y) => { f(a); return x - y; }); } catch (e) { return [e.name, a]; } return a; },
    reduce: (a, f) => a.reduce((s, v) => { if (v === 2) f(a); return s + v; }), json: (a, f) => JSON.stringify([...a, { toJSON() { f(a); return a; } }]), length: (a, f) => { try { a.splice({ valueOf() { f(a); return 0; } }, 1); } catch (e) { return [e.name, a]; } return a; },
    apply: (a, f) => Math.max.apply({}, (f(a), a)), fill: (a, f) => { try { a.fill(9, { valueOf() { f(a); return 0; } }); } catch (e) { return [e.name, a]; } return a; },
})) {
    const got = show(walk([1, 2, 3, 4], Object.freeze)), want = show(walk([1, 2, 3, 4], slowly));
    check(got === want, "freeze during " + what + "\n got " + got + "\nwant " + want);
}

// getters on the prototype are asked only for what the array does not have
Object.defineProperty(Array.prototype, 3, { get() { return "from the prototype"; }, configurable: true });
check(show([...Object.freeze([1, 2, 3])]) === "[object Array]{0wec:1,1wec:2,2wec:3,lengthw:3}" && Object.freeze([1, 2, 3])[3] === "from the prototype", "a getter behind the elements");
{ const a = [1, 2]; a.length = 5; Object.freeze(a); check(a[3] === "from the prototype" && a.slice()[3] === "from the prototype" && a.concat()[3] === "from the prototype" && a.indexOf("from the prototype") === 3, "a getter in a gap"); }
delete Array.prototype[3];

// what the elements hold lives as long as the array, and no longer
const refs = [];
let kept = [];
for (let i = 0; i < 200; i++) {
    const o = { i, text: "text" + i }, a = [o, "part" + i, [i]];
    a.push(a);
    if (i % 2) a.back = kept;
    kept.push(Object.freeze(a));
    refs.push(new WeakRef(o));
}
if (typeof gc === "function") gc();
check(kept.every((a, i) => a[0].i === i && a[0].text === "text" + i && a[1] === "part" + i && a[2][0] === i && a[3] === a), "elements after a collection");
kept = null;

// templates are frozen arrays, too
const tag = s => s;
check(Object.isFrozen(tag`a${1}b`) && Object.isFrozen(tag`a${1}b`.raw) && tag`a${1}b`.join() === "a,b" && tag`\n`.raw[0] === "\\n", "templates");

// objects whose blocks are shorter than an array's, some of them at the very end of their page
const small = [];
for (let i = 0; i < 6000; i++)
    small.push({});
small.forEach(Object.freeze);
check(small.every(Object.isFrozen), "small objects");

// frozen while it and what it holds are new, then young collections: garbage of many times the nursery's size, with no call of gc()
{
    const all = [];
    let junk = null;
    for (let i = 0; i < 3000; i++) {
        const a = [{ i }, "y" + i, [i, { d: i + 0.5 }], () => i];
        if (i % 3 === 0) a[0].up = a;
        Object.freeze(a);
        if (i % 2 === 0) all.push(a);
        for (let k = 0; k < 100; k++) junk = { k, junk: [k, "j" + k] };
    }
    check(junk.k === 99 && all.every((a, n) => a.length === 4 && a[0].i === 2 * n && a[1] === "y" + 2 * n && a[2][1].d === 2 * n + 0.5 && a[3]() === 2 * n && (2 * n % 3 || a[0].up === a)), "frozen in the nursery");
}

// many of them
let sum = 0;
for (let i = 0; i < 1000; i++) {
    const a = Object.freeze([i, "x" + i, { i }, i + 0.5]);
    sum += a[0] + a[2].i + a[3] + a.length;
}
check(sum === 1502500 + 500, "many: " + sum);

// last, since it changes every array: Array.prototype with elements, frozen
Array.prototype[1] = "p1";
Object.freeze(Array.prototype);
check([0, , 2][1] === "p1" && [][1] === "p1" && Object.freeze([5])[1] === "p1" && !(2 in []) && Object.isFrozen(Array.prototype), "Array.prototype itself");
{ const a = []; a[0] = 1; let threw = false; try { (function () { "use strict"; a[1] = 2; })(); } catch (e) { threw = e instanceof TypeError; } check(threw && a.length === 1, "a read-only element of Array.prototype"); }
