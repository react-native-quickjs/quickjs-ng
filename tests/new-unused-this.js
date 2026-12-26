// A constructor that has no use for `this`: the object it returns outlives the collections that run in the constructor.
let count = 0;             // different ones, because a collection has to come at the right time
const gc = globalThis.gc ?? globalThis.std?.gc ?? (() => {});

function allocate(n) {
    for (let i = 0; i < n; i++)
        ({ y: i });
}

function kept() {
    const a = [];
    for (let i = 0; i < 3000; i++)
        a.push({ x: i });
    return a;
}

function Plain() { allocate(count); }
function InPlace() { for (let i = 0; i < count; i++) ({ y: i }); }
function Asked() { gc(); kept(); }
function Catches(a) { try { for (let i = 0; i < count; i++) ({ y: i }); } catch (e) { return () => a; } }
function Captures(a) { const f = () => a; for (let i = 0; i < count; i++) ({ y: i }); f(); }
function Fewer(a, b, c) { for (let i = 0; i < count; i++) ({ y: i }); }
function Throws() { for (let i = 0; i < count; i++) ({ y: i }); throw new Error("thrown"); }
function Nested(n) { if (n > 0) new Nested(n - 1); else allocate(count); }
class Base { constructor() { for (let i = 0; i < count; i++) ({ y: i }); } }
class Sub extends Base { constructor() { super(); allocate(1000); } }

const all = [Plain, InPlace, Asked, Catches, Captures, Fewer, Nested, Base, Sub];
for (let round = 0; round < 12; round++) {
    count = 20000 + 15000 * round;
    for (const F of all) {
        for (const o of [new F(3), new F(...[3]), Reflect.construct(F, [3]), Reflect.construct(F, [3], Sub)]) {
            const others = kept(), p = Object.getPrototypeOf(o);        // what was freed is used again by now

            if ((p !== F.prototype && p !== Sub.prototype) || Object.keys(o).length !== 0)
                throw new Error(F.name + " returned another object: " + JSON.stringify(o));
            o.mark = F.name;
            if (o.mark !== F.name || Object.keys(o).join() !== "mark")
                throw new Error(F.name + " returned an object that is used twice");
        }
    }
    let threw = 0;
    try { new Throws(); } catch (e) { threw = e.message === "thrown"; }
    if (!threw)
        throw new Error("nothing was thrown");
}
