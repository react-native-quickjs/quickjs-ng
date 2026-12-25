/* `for await` waits for return() of its iterator when the body throws, before the error goes on, and does not call it when next() has failed. */
import { assert } from "./assert.js";

const log = [];
async function* source() {
    try {
        yield 1;
        yield 2;
    } finally {
        log.push("cleanup");
        await 0;
        log.push("cleaned");
    }
}
const leave = {
    throw: async (o) => { for await (const x of o) throw "body"; },
    pattern: async (o) => { for await (const [x] of o) ; },
    reject: async (o) => { for await (const x of o) await Promise.reject("body"); },
    nested: async (o) => { for await (const x of [1]) for await (const y of o) throw "body"; },
    generator: (o) => (async function* () { for await (const x of o) throw "body"; })().next(),
    resumed: async (o) => { const g = (async function* () { for await (const x of o) yield x; })(); await g.next(); await g.throw("body"); },
};
for (const how in leave) {
    log.length = 0;
    try {
        await leave[how](source());
    } catch (e) {
        log.push(e instanceof TypeError ? "body" : e);
    }
    assert(log.join(), "cleanup,cleaned,body", how);
}

const iterator = (next, more = {}) => {
    const o = { [Symbol.asyncIterator]() { return this; }, next, return() { log.push("return"); return {}; } };
    return Object.defineProperties(o, Object.getOwnPropertyDescriptors(more));
};
const value = () => ({ value: 1, done: false });
const all = {
    "next throws": [iterator(() => { throw "next"; }), "next", "next"],
    "next rejects": [iterator(() => Promise.reject("next")), "next", "next"],
    "no object": [iterator(() => 1), "TypeError", "TypeError"],
    "done throws": [iterator(() => ({ get done() { throw "done"; } })), "done", "done"],
    "value throws": [iterator(() => ({ get value() { throw "value"; } })), "value", "value"],
    "end": [iterator(() => ({ value: 1, done: true })), "end", "end"],
    "plain": [iterator(value), "return,body", "return,left"],
    "no return": [iterator(value, { return: undefined }), "body", "left"],
    "return throws": [iterator(value, { return() { throw "return"; } }), "body", "return"],
    "return getter throws": [iterator(value, { get return() { throw "getter"; } }), "body", "getter"],
    "return rejects": [iterator(value, { return() { return Promise.reject("return"); } }), "body", "return"],
    "return gives no object": [iterator(value, { return() { return 1; } }), "body", "TypeError"],
};
for (const name in all) {
    const [o, thrown, left] = all[name];
    for (const [fails, want] of [[true, thrown], [false, left]]) {
        log.length = 0;
        try {
            log.push(await (async () => {
                for await (const x of o) {
                    if (fails)
                        throw "body";
                    return "left";
                }
                return "end";
            })());
        } catch (e) {
            log.push(e instanceof Error ? e.name : e);
        }
        assert(log.join(), want, name);
    }
}

/* closures, continue and labels */
let sum = 0;
outer: for await (const x of [1, 2, 3, 4]) {
    const f = () => x;
    for await (const y of source()) {
        if (x === 2)
            continue outer;
        if (x === 4)
            break outer;
        sum += f() * y;
    }
}
assert(sum, 1 * 3 + 3 * 3);

/* A synchronous iterator is closed once when a promise it gave is rejected, and not when its own next() has failed or it has ended. */
const sync = (next, more) => ({ [Symbol.iterator]() { return { next, return() { log.push("return"); return {}; }, ...more }; } });
const syncs = {
    "rejected": [sync(() => ({ value: Promise.reject("value"), done: false })), "return,value"],
    "rejected at the end": [sync(() => ({ value: Promise.reject("value"), done: true })), "value"],
    "no promise of it": [sync(() => ({ value: Object.defineProperty(Promise.resolve(1), "constructor", { get() { throw "constructor"; } }), done: false })), "return,constructor"],
    "next throws": [sync(() => { throw "next"; }), "next"],
    "return throws": [sync(() => ({ value: Promise.reject("value"), done: false }), { return() { log.push("return"); throw "other"; } }), "return,value"],
    "body throws": [sync(() => ({ value: Promise.resolve(1), done: false })), "return,body"],
};
for (const name in syncs) {
    const [o, want] = syncs[name];
    for (const loop of [async () => { for await (const x of o) throw "body"; }, async () => { for await (const x of (async function* () { yield* o; })()) throw "body"; }]) {
        log.length = 0;
        try { await loop(); } catch (e) { log.push(e); }
        assert(log.join(), want, name);
    }
}
