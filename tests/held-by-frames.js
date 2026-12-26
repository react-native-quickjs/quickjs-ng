// Values that only a frame holds outlive collections: the frame of a parked generator or async function, and one that waits for a callback.
const gc = globalThis.gc ?? globalThis.std?.gc ?? (() => {});

let kept;
function churn() {
    const a = [];
    for (let i = 0; i < 300; i++)
        a.push({ x: i, y: [i] }, [i, "s" + i]);
    kept = a;
    if (++churn.n % 8 === 0)
        gc();
}
churn.n = 0;

function same(got, want, what) {
    if (got !== want)
        throw new Error(what + ": " + got + ", not " + want);
}

const list = (...a) => a.map(o => o === undefined ? "u" : o.v ?? o.length).join();

// what each holds when it is parked: a variable, arguments, parts of a call, of an array, of an object, of a string, an iterator, a captured one
const parked = {
    *variable(v) { const o = { v }; yield; return list(o); },
    *argument(v) { arguments[0] = { v }; yield; return list(arguments[0]); },
    *call(v) { return list({ v }, yield, { v: v + 1 }, yield, [v]); },
    *array(v) { return list(...[{ v }, yield, [v, v], yield]); },
    *object(v) { const o = { a: { v }, b: yield, ...{ c: { v } }, d: yield }; return list(o.a, o.b, o.c, o.d); },
    *string(v) { return `${{ toString: () => v }}${yield}${v}` + list({ v }, yield); },
    *loop(v) { let s = ""; for (const o of [{ v }, { v: 2 }]) { yield; s += o.v; } return s; },
    *destructured(v) { const { a, b = yield, c: { d } } = { a: { v }, c: { d: { v } } }; yield; return list(a, b, d); },
    *captured(v) { let o = { v }; const f = () => o; yield; o = { v: f().v + 1 }; yield; return list(f()); },
    *caught(v) { try { yield; throw { v }; } catch (e) { yield; return list(e); } finally { yield; } },
    *inner(v) { const o = { v }; const r = yield* (function* (p) { const q = { v: p.v }; yield; return [q, p]; })({ v }); return list(o, ...r); },
    *made(v) { class C { v = v; } const o = new C(), b = list.bind(null, o); yield; return b(o); },
    *entries(v) { const m = new Map([[{ v }, { v }]]), e = m.entries().next().value; m.clear(); yield; return list(...e); },
};

function start(many, resume) {
    const all = [];
    for (let i = 0; i < many; i++) {
        for (const name in parked)
            all.push([name, i, parked[name](i)]);
        all.slice(-13).forEach(x => x[2].next());
        churn();
    }
    let s = "";
    for (const [name, i, g] of all) {
        let r;
        do {
            churn();
            r = g.next();
        } while (!r.done);
        s += name + i + "=" + r.value + ";";
    }
    return s;
}

const want = i => `variable${i}=${i};argument${i}=${i};call${i}=${i},u,${i + 1},u,1;array${i}=${i},u,2,u;object${i}=${i},u,${i},u;` +
    `string${i}=${i}undefined${i}${i},u;loop${i}=${i}2;destructured${i}=${i},u,${i};captured${i}=${i + 1};caught${i}=${i};inner${i}=${i},${i},${i};` +
    `made${i}=${i},${i};entries${i}=${i},${i};`;
for (let round = 0; round < 6; round++)
    same(start(4), want(0) + want(1) + want(2) + want(3), "parked");

async function waits(v) {
    const o = { v };
    return list(o, await undefined, { v: v + 1 }, await { v: 3 }, [await v]);
}

// the caller holds o, p and what it has made of the call so far, while the callback fills the nursery
const box = { get g() { churn(); return 1; }, set g(x) { churn(); }, valueOf() { churn(); return 2; }, toString() { churn(); return "t"; },
    [Symbol.iterator]() { churn(); let n = 0; return { next() { churn(); return { done: n++ === 2, value: { v: n } }; } }; } };
const proxy = new Proxy({}, { get(t, k) { churn(); return { v: String(k) }; }, has() { churn(); return true; }, ownKeys() { churn(); return ["k"]; },
    getOwnPropertyDescriptor() { churn(); return { value: { v: 8 }, enumerable: true, configurable: true }; } });
const waiting = {
    getter(v) { const o = { v }, p = [v, v]; return list(o, { v: box.g }, p); },
    setter(v) { const o = { v }; box.g = { v }; return list(o, { v: 1 }, [v, v]); },
    number(v) { const o = { v }; return list(o, { v: +box - 1 }, [v, v]); },
    add(v) { const o = { v }; return list(o, { v: box * 1 - 1 }, box < v ? [1, 2] : [v, v]); },
    text(v) { const o = { v }; return list(o, { v: `${box}`.length }, [v, v]); },
    key(v) { const o = { v, t: 1 }; return list(o, { v: o[box] }, [v, v]); },
    spread(v) { const o = { v }; const a = [o, ...box]; return list(a[0], a[1], a); },
    pattern(v) { const o = { v }; const [a, b] = box; return list(o, a, [b, b]); },
    loop(v) { const o = { v }; let s; for (const x of box) s ??= x; return list(o, s, [v, v]); },
    map(v) { const o = { v }; const a = [1, 2].map(x => { churn(); return { v: x }; }); return list(o, a[0], a); },
    sort(v) { const o = { v }; const a = [{ v: 2 }, { v: 1 }].sort((x, y) => { churn(); return x.v - y.v; }); return list(o, a[0], a); },
    replace(v) { const o = { v }; return list(o, { v: "ab".replace(/a/g, () => { churn(); return ""; }).length }, [v, v]); },
    apply(v) { const o = { v }; return list(o, Reflect.apply(function () { churn(); return { v: 1 }; }, { v }, [{ v }]), [v, v]); },
    make(v) { const o = { v }; return list(o, new (class { constructor() { churn(); this.v = 1; } })(), [v, v]); },
    proxy(v) { const o = { v }; return list(o, { v: proxy.a.v.length }, [v, "k" in proxy]); },
    copy(v) { const o = { v }; const c = { ...proxy }; return list(o, { v: c.k.v - 7 + 0 * v }, [v, c]) || c.k; },
    json(v) { const o = { v }; return list(o, { v: JSON.parse(JSON.stringify({ toJSON() { churn(); return 1; } })) }, [v, v]); },
};
// list prefers .v to .length; the last one is an array of two everywhere
for (let round = 0; round < 60; round++) {
    for (const name in waiting) {
        const r = waiting[name](round);
        if (name !== "copy")
            same(r, name === "spread" ? round + ",1,3" : round + ",1,2", name);
        else
            same(r.split(",").length, 3, name);
    }
}

Promise.all([0, 1, 2, 3].map(waits)).then(a => {
    same(a.join(";"), "0,u,1,3,1;1,u,2,3,1;2,u,3,3,1;3,u,4,3,1", "async");
    globalThis.heldByFramesDone = true;
}).catch(e => { console.log("FAILED", e); throw e; });
churn();
