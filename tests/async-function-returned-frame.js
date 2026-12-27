import * as std from "qjs:std";
import * as os from "qjs:os";
import { assert } from "./assert.js";

// An async function that has returned keeps nothing alive but what its closures name. A closure over a local of an async function holds the
// function's frame while the local is in there. The frame stayed when the function returned, and with it all its other locals, for as long as one
// such closure was used.

const refs = {}, kept = {};

async function plain() {
    await 1;
    const big = { a: 1 };
    const t = 2;
    refs.plain = new WeakRef(big);
    kept.plain = () => t;
}

// two closures share a variable, also after the function returned
async function shared(arg) {
    await null;
    const big = [arg];
    let n = 10;
    refs.shared = new WeakRef(big);
    refs.arg = new WeakRef(arg);
    kept.add = () => ++n;
    kept.get = () => n;
    return n;
}

async function loops() {
    kept.each = [];
    for (let i = 0; i < 3; i++) {
        const big = { i };
        await i;
        (refs.each ||= []).push(new WeakRef(big));
        kept.each.push(() => i);
    }
}

async function leaves() {
    const big = {}, name = "x";
    refs.leaves = new WeakRef(big);
    kept.leaves = () => name;
    try {
        for (const v of [1, 2, 3]) {
            await v;
            if (v === 2)
                return kept.leaves;
        }
    } finally {
        await 0;
    }
}

// what a closure does name stays
async function named() {
    await 1;
    const big = { a: 7 };
    refs.named = new WeakRef(big);
    kept.named = () => big.a;
}

let results;
Promise.all([plain(), shared({}), loops(), leaves(), named()]).then(r => { results = r; });

os.setTimeout(() => {
    std.gc();
    os.setTimeout(() => {
        std.gc();
        assert(results[1], 10);
        assert(results[3], kept.leaves);
        assert(kept.plain(), 2);
        assert(kept.add(), 11);
        assert(kept.add(), 12);
        assert(kept.get(), 12);
        assert(kept.each.map(f => f()).join(), "0,1,2");
        assert(kept.leaves(), "x");
        assert(kept.named(), 7);
        assert(refs.named.deref() !== undefined, true);
        assert(refs.plain.deref(), undefined);
        assert(refs.shared.deref(), undefined);
        assert(refs.arg.deref(), undefined);
        for (const r of refs.each)
            assert(r.deref(), undefined);
        assert(refs.leaves.deref(), undefined);
    }, 1);
}, 1);
