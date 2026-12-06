// `{...src}` into an empty object adopts the source's shape when every source
// property is enumerable, writable, configurable data and both objects share a
// prototype. The copy must equal the property-by-property definition the spec
// gives, and the two objects must stay independent afterwards.

function check(cond, what) {
    if (!cond)
        throw new Error("spread-shape-clone: " + what);
}
function keys(o) {
    return Reflect.ownKeys(o).map(String).join(",");
}

// plain copy: same values, a separate object, independent in both directions
{
    const s = { width: 1, height: 2, margin: 3 };
    const t = { ...s };
    check(t !== s, "identity");
    check(keys(t) === "width,height,margin", "keys " + keys(t));
    check(t.width === 1 && t.height === 2 && t.margin === 3, "values");
    t.width = 10;
    s.height = 20;
    check(s.width === 1 && t.height === 2, "independent stores");
    t.extra = 1;
    check(!("extra" in s), "add to target leaks into source");
    s.more = 1;
    check(!("more" in t), "add to source leaks into target");
    delete t.margin;
    check(s.margin === 3 && keys(t) === "width,height,extra", "delete on target " + keys(t));
}

// properties after the spread, and the spread overriding earlier ones
{
    const s = { a: 1, b: 2 };
    const t = { ...s, key: "k", a: 9 };
    check(keys(t) === "a,b,key" && t.a === 9 && s.a === 1, "override " + keys(t));
    const u = { x: 0, ...s };
    check(keys(u) === "x,a,b", "non-empty target " + keys(u));
}

// own key order: integer keys first, ascending, then strings, then symbols
{
    const sym = Symbol("s");
    const s = { b: 1, 2: "two", [sym]: "sym", a: 2, 1: "one" };
    const t = { ...s };
    check(keys(t) === "1,2,b,a,Symbol(s)", "order " + keys(t));
    check(t[sym] === "sym" && t[1] === "one", "symbol and index values");
}

// the copy's properties are always enumerable, writable and configurable
{
    const s = {};
    Object.defineProperty(s, "ro", { value: 1, enumerable: true, writable: false, configurable: true });
    Object.defineProperty(s, "hidden", { value: 2, enumerable: false, writable: true, configurable: true });
    s.plain = 3;
    const t = { ...s };
    const d = Object.getOwnPropertyDescriptor(t, "ro");
    check(d.writable && d.enumerable && d.configurable, "attributes of a read-only source property");
    check(!("hidden" in t) && keys(t) === "ro,plain", "non-enumerable copied " + keys(t));
    const f = { ...Object.freeze({ a: 1 }) };
    check(!Object.isFrozen(f) && Object.getOwnPropertyDescriptor(f, "a").writable, "frozen source");
    const n = { ...Object.preventExtensions({ a: 1 }) };
    check(Object.isExtensible(n), "non-extensible source");
}

// a deleted source property is not copied, and the target can add it back
{
    const s = { a: 1, b: 2, c: 3 };
    delete s.b;
    const t = { ...s };
    check(keys(t) === "a,c", "deleted " + keys(t));
    t.b = 5;
    check(keys(t) === "a,c,b" && !("b" in s), "re-add " + keys(t));
}

// a different prototype: the copy is still an ordinary object
{
    const s = Object.create(null);
    s.a = 1;
    const t = { ...s };
    check(Object.getPrototypeOf(t) === Object.prototype, "prototype");
    check(t.hasOwnProperty("a") && t.a === 1, "null-prototype source");
    const p = { inherited: 1 };
    const q = Object.create(p);
    q.own = 2;
    const r = { ...q };
    check(keys(r) === "own" && !("inherited" in r), "inherited copied " + keys(r));
}

// accessors run once, and their value is copied
{
    let calls = 0;
    const s = { get g() { calls++; return 7; }, v: 1 };
    const t = { ...s };
    check(calls === 1 && t.g === 7 && Object.getOwnPropertyDescriptor(t, "g").value === 7, "getter");
}

// many copies of one shape, each changed afterwards, plus a source that
// changes shape between copies
{
    const s = { w: 1, h: 2 };
    const all = [];
    for (let i = 0; i < 2000; i++) {
        const t = { ...s, i };
        t.w += i;
        all.push(t);
        if (i === 1000)
            s.late = true;
    }
    for (let i = 0; i < 2000; i++) {
        const t = all[i];
        check(t.w === 1 + i && t.h === 2 && t.i === i, "copy " + i);
        check(("late" in t) === (i > 1000), "late property " + i);
    }
    check(s.w === 1, "source unchanged");
}

// object values are shared, not copied, and their references counted
{
    const inner = { deep: 1 };
    let t = { ...{ inner, list: [1, 2] } };
    check(t.inner === inner, "shared value");
    t = null;
    check(inner.deep === 1, "value alive");
}

// arrays, strings and class instances take the generic path
{
    check(keys({ ...[5, 6] }) === "0,1", "array source");
    check(keys({ ..."ab" }) === "0,1", "string source");
    class C { constructor() { this.x = 1; } }
    const t = { ...new C() };
    check(Object.getPrototypeOf(t) === Object.prototype && t.x === 1, "class instance source");
}

if (typeof print === "function")
    print("ok");
