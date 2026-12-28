// Calls of bound functions, of `call` and `apply` that are bound to a function, and of Reflect.apply, in compiled code.
function same(a, b, what) { if (!Object.is(a, b)) throw new Error(what + ": " + String(a) + ", not " + String(b)); }
function fails(f, type, what) { let e; try { f(); } catch (x) { e = x; } if (!(e instanceof type)) throw new Error(what + ": " + String(e)); }
const { bind, call, apply } = Function.prototype, uncurry = bind.bind(call), listed = bind.bind(apply), N = 2000;
const charCodeAt = uncurry("".charCodeAt), slice = uncurry("".slice), mapGet = uncurry(Map.prototype.get), has = uncurry(Object.prototype.hasOwnProperty);
const max = listed(Math.max), push = uncurry([].push), forEach = uncurry([].forEach), map = uncurry([].map), reflect = Reflect.apply;
const o = { x: 3, add(a, b) { return this.x + a + b; } }, add = uncurry(o.add), m = new Map([[1, "one"], [2, "two"]]);

// functions of the engine
for (let i = 0; i < N; i++) {
    same(charCodeAt("abcd", i & 3), 97 + (i & 3), "charCodeAt");
    same(charCodeAt("abcd", 9), NaN, "charCodeAt outside");
    same(slice("hello", 1, 3), "el", "slice");
    same(mapGet(m, 1 + (i & 1)), i & 1 ? "two" : "one", "get");
    same(has(o, i & 1 ? "x" : "y"), (i & 1) === 1, "has");
    same(max(null, [i, 5, 7]), Math.max(i, 7), "max");
    let sum = 0;
    forEach([1, 2, 3], (v) => { sum += v * i; });
    same(sum, 6 * i, "forEach");
    same(map([1, 2, 3], (v) => v + i).join(), [1 + i, 2 + i, 3 + i].join(), "map");
}
const list = [];
for (let i = 0; i < N; i++) same(push(list, i, i), 2 * i + 2, "push");

// functions of the program: what is bound, too few and too many arguments, `this`
function strict(a, b, c) { "use strict"; return [this, a, b, c, arguments.length]; }
const sloppy = new Function("a", "b", "return [this, a, b, arguments.length];"), key = Symbol("key");
const one = strict.bind(o, 1), two = one.bind("no", key, 1.5), ustrict = uncurry(strict), usloppy = uncurry(sloppy), inner = uncurry(two), lstrict = listed(strict);
const eq = (r, ...w) => { same(r.length, w.length, "length"); for (let k = 0; k < w.length; k++) same(r[k], w[k], "part " + k); };
for (let i = 0; i < N; i++) {
    eq(one(), o, 1, undefined, undefined, 1);
    eq(one(i), o, 1, i, undefined, 2);
    eq(one(i, "z", 3, 4), o, 1, i, "z", 5);
    eq(two(i), o, 1, key, 1.5, 4);
    eq(ustrict(), undefined, undefined, undefined, undefined, 0);
    eq(ustrict(i, "z"), i, "z", undefined, undefined, 1);
    eq(usloppy(null, i), globalThis, i, undefined, 1);
    same(typeof usloppy("s", i)[0], "object", "a primitive as this");
    eq(inner("ignored", i), o, 1, key, 1.5, 4);
    eq(lstrict(o, [i, 2]), o, i, 2, undefined, 2);
    eq(lstrict(o), o, undefined, undefined, undefined, 0);
    eq(lstrict(o, null), o, undefined, undefined, undefined, 0);
    eq(reflect(strict, o, [i]), o, i, undefined, undefined, 1);
    eq(reflect(strict, o, [i, , 3]), o, i, undefined, 3, 3);
    eq(reflect(one, "no", [i, 2]), o, 1, i, 2, 3);
    eq(strict.apply(o, [i, "b"]), o, i, "b", undefined, 2);
    eq(strict.apply(o), o, undefined, undefined, undefined, 0);
    same(add(o, i, 1), 4 + i, "add");
}

// the list is used after the call, made elsewhere, no array, or changed by who gets it
const keep = (f, t, ...rest) => { const r = reflect(f, t, rest); return r + rest.length; };
const lists = [[1, 2], [3, 4, 5], { length: 2, 0: 6, 1: 7 }, []];
for (let i = 0; i < N; i++) {
    same(keep(o.add, o, i, 2), 5 + i + 2, "rest");
    const l = lists[i & 3], r = reflect(strict, l, l);
    same(r[4], l.length, "a list from elsewhere");
    same(r[1], l[0], "its first");
    const own = [i, i + 1];
    same(reflect((a, b) => { own[0] = -1; return a + b; }, null, own) + own[0], 2 * i, "a list that changes");
}

// what a place calls changes: the target, the bound function, whether it is one
const several = [one, two, strict.bind(null), sloppy.bind(o, 9), (a) => [a]];
const at = (f, a) => f(a);
for (let i = 0; i < N; i++) { const k = i < N / 2 ? 0 : i % 5; eq(at(several[k], i), ...several[k].call(null, i)); }
for (let i = 0; i < N; i++) { const b = o.add.bind({ x: i }, 1); same(b(2), i + 3, "bound each time"); }
let used = uncurry(o.add);
const through = (i) => used(o, i, 0);
for (let i = 0; i < N; i++) { if (i === N / 2) used = uncurry(function (a) { return a * this.x; }); same(through(i), i < N / 2 ? 3 + i : 3 * i, "replaced"); }

// errors, `new`, classes
class C { constructor(v) { this.v = v; this.t = new.target; } get w() { return this.v; } }
const K = C.bind(null, 5), notCalled = uncurry(C), nothing = call.bind({}), nolist = listed(strict);
let count = 0;
for (let i = 0; i < 300; i++) {
    const k = new K();
    same(k.v, 5, "new"); same(k.t, C, "new.target");
    fails(() => K(), TypeError, "a class without new");
    fails(() => notCalled({}), TypeError, "a bound class");
    fails(() => nothing(1), TypeError, "call of nothing");
    fails(() => nolist(o, 1), TypeError, "a list that is none");
    fails(() => reflect(strict, o), TypeError, "no list");
    fails(() => reflect({}, o, []), TypeError, "no function");
    fails(() => mapGet({}, 1), TypeError, "get of no map");
    fails(() => new ustrict(), TypeError, "new of an uncurried function");
    try { reflect(() => { throw i; }, null, []); } catch (e) { count += e === i; }
}
same(count, 300, "thrown through");
const again = uncurry(function (n) { return again(this, n + 1); });
fails(() => again(o, 0), RangeError, "without an end");
let deep = strict;
for (let i = 0; i < 20; i++) deep = deep.bind(i);
for (let i = 0; i < N; i++) eq(deep(i), 0, i, undefined, undefined, 1);
let many = strict;
for (let i = 0; i < 12; i++) many = many.bind(o, i);
for (let i = 0; i < N; i++) eq(many(i), o, 0, 1, 2, 13);
const old = call;
for (let i = 0; i < N; i++) same(uncurry(old)(o.add, o, i, 1), 4 + i, "call of call");
print("ok");
