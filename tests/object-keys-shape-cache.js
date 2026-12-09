// Object.keys of an object with no exotic handlers is read from its shape and remembered on the shape. The remembered keys must
// follow every change of the key list: an added property, a deleted one (also with a later add and a compaction), an enumerable
// bit changed by defineProperty, objects sharing the shape, a shape copied by an in-place edit, symbols and array-index keys.
// Each answer is compared with getOwnPropertyNames filtered by propertyIsEnumerable, which takes the general path.

function check(cond, what) {
    if (!cond)
        throw new Error("object-keys-shape-cache: " + what);
}
function reference(o) {
    return Object.getOwnPropertyNames(o).filter(function (k) { return Object.prototype.propertyIsEnumerable.call(o, k); });
}
function same(o, what) {
    // twice: the first call may fill the cache, the second reads it
    var a = Object.keys(o), b = Object.keys(o), r = reference(o);
    check(JSON.stringify(a) === JSON.stringify(r), what + ": " + JSON.stringify(a) + " vs " + JSON.stringify(r));
    check(JSON.stringify(b) === JSON.stringify(r), what + " (again): " + JSON.stringify(b) + " vs " + JSON.stringify(r));
    check(a !== b, what + ": a fresh array each call");
}

var o = { a: 1, b: 2, c: 3 };
same(o, "literal");
o.d = 4;
same(o, "added");
delete o.b;
same(o, "deleted");
o.b = 5;
same(o, "deleted then added");
for (var i = 0; i < 40; i++) o["k" + i] = i;
for (i = 0; i < 38; i++) delete o["k" + i];
same(o, "many deleted (compaction)");
o.z = 1;
same(o, "added after compaction");

var p = { x: 1, y: 2 }, q = { x: 3, y: 4 };
same(p, "shared shape p");
same(q, "shared shape q");
Object.defineProperty(q, "x", { enumerable: false });
same(q, "enumerable bit cleared");
same(p, "the other object of the shape");
Object.defineProperty(q, "x", { enumerable: true });
same(q, "enumerable bit set again");

var r = { u: 1, v: 2 };
same(r, "before setter");
Object.defineProperty(r, "u", { get: function () { return 9; }, enumerable: true, configurable: true });
same(r, "data property made an accessor");
Object.defineProperty(r, "w", { value: 3, enumerable: false });
same(r, "non-enumerable added");

var s = { m: 1 };
s[Symbol.for("sym")] = 2;
same(s, "symbol key");
s["4294967295"] = 3;
same(s, "a large numeric-looking key");
s[7] = 4;
same(s, "an index key");

var proto = { inherited: 1 };
var t = Object.create(proto);
t.own = 1;
same(t, "inherited keys are not own");
Object.setPrototypeOf(t, { other: 2 });
same(t, "prototype changed");

// many objects of a few shapes, in a loop a compiled build may run
var objs = [], n, h = 0;
for (n = 0; n < 2000; n++) {
    var x = { id: n, a: n & 3 };
    if (n & 1) x.b = 1;
    if (n % 3 === 0) delete x.a;
    objs.push(x);
}
for (n = 0; n < objs.length; n++) {
    var ks = Object.keys(objs[n]);
    h = (h * 31 + ks.length + ks.join("").length) | 0;
    if ((n & 255) === 0) same(objs[n], "loop object " + n);
}
var h2 = 0;
for (n = 0; n < objs.length; n++) {
    var ks2 = reference(objs[n]);
    h2 = (h2 * 31 + ks2.length + ks2.join("").length) | 0;
}
check(h === h2, "loop checksum " + h + " vs " + h2);
