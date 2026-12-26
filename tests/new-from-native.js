// The object a built-in function gets from `new C()` outlives collections, also when the built-in puts it into another object.
const gc = globalThis.gc ?? globalThis.std?.gc ?? (() => {});

function churn() {
    const a = [];
    gc();
    for (let i = 0; i < 3000; i++)
        a.push({ x: i }, [i, i]);
    return a;
}

function C(executor) { this.mark = 7; if (typeof executor === "function") executor(() => {}, () => {}); }
function Empty(executor) { if (typeof executor === "function") executor(() => {}, () => {}); }
const make = Reflect.construct;

function check(o, F, what) {
    if (o === null || typeof o !== "object" || Object.getPrototypeOf(o) !== F.prototype || Object.keys(o).join() !== (F === C ? "mark" : ""))
        throw new Error(what + ": another object, " + JSON.stringify(o));
}

for (let i = 0; i < 300; i++) {     // until they are compiled
    new C(null);
    new Empty(null);
    make(C, [1]);
    make(Empty, [1]);
}
for (let round = 0; round < 40; round++) {
    for (const F of [C, Empty]) {
        const r = Promise.withResolvers.call(F);
        churn();
        check(r.promise, F, "withResolvers");

        const list = [F, F, F].map(make.bind(null, F, [1]));        // new.target is the element
        churn();
        for (const o of list)
            check(o, F, "map");

        const parsed = JSON.parse("[1,2]", function (k, v) { return k === "" ? v : make(F, [v]); });
        churn();
        parsed.forEach(o => check(o, F, "reviver"));
    }
}
