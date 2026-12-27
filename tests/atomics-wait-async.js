import * as os from "qjs:os";
import { assert, assertThrows } from "./assert.js";

// promises of Atomics.waitAsync are settled by the event loop, for this thread and for others
const a = new Int32Array(new SharedArrayBuffer(16)), b = new BigInt64Array(new SharedArrayBuffer(16));
const same = (x, y) => assert(JSON.stringify(x), JSON.stringify(y));

assert(Atomics.waitAsync.length, 4);
same(Atomics.waitAsync(a, 0, 1), { async: false, value: "not-equal" });
same(Atomics.waitAsync(a, 0, 1, 0), { async: false, value: "not-equal" });
same(Atomics.waitAsync(a, 0, 0, 0), { async: false, value: "timed-out" });
same(Atomics.waitAsync(b, 1, 0n, -5), { async: false, value: "timed-out" });
assertThrows(TypeError, () => Atomics.waitAsync(new Int32Array(4), 0, 0));
assertThrows(TypeError, () => Atomics.waitAsync(new Int16Array(a.buffer), 0, 0));
assertThrows(RangeError, () => Atomics.waitAsync(a, 4, 0));
assertThrows(TypeError, () => Atomics.waitAsync(a, 0, 0, Symbol()));
assert(Atomics.notify(a, 0), 0);

// in the order they came, as many as asked for, each once
{
    const log = [], all = [];
    for (let i = 0; i < 5; i++) {
        const { async, value } = Atomics.waitAsync(a, 0, 0, i === 2 ? 1e6 : undefined);
        assert(async, true);
        assert(Object.getPrototypeOf(value), Promise.prototype);
        all.push(value.then((v) => log.push(i + v)));
    }
    assert(Atomics.notify(a, 1), 0);
    assert(Atomics.notify(a, 0, 0), 0);
    assert(Atomics.notify(a, 0, 2), 2);
    Promise.resolve().then(() => log.push("job"));
    assert(Atomics.notify(a, 0), 3);
    assert(Atomics.notify(a, 0), 0);
    await Promise.all(all);
    assert(log.join(), "job,0ok,1ok,2ok,3ok,4ok");
}
// timeouts in the order of their ends
{
    const log = [], t = os.now();
    await Promise.all([60, 20, 40, 20.5].map((ms) => Atomics.waitAsync(b, 0, 0n, ms).value.then((v) => {
        assert(os.now() - t >= ms * 1000 - 1);
        log.push(ms + v);
    })));
    assert(log.join(), "20timed-out,20.5timed-out,40timed-out,60timed-out");
    assert(Atomics.notify(b, 0), 0);
}
// the memory is kept while a promise waits there, and a dropped promise still counts
{
    (() => { for (let i = 0; i < 100; i++) Atomics.waitAsync(new Int32Array(new SharedArrayBuffer(64)), 0, 0); })();
    for (let i = 0; i < 200; i++)
        assert(Atomics.notify(new Int32Array(new SharedArrayBuffer(64)), 0), 0);
    Atomics.waitAsync(a, 1, 0);
    assert(Atomics.notify(a, 1), 1);
}
// a worker that sleeps in Atomics.wait and one that waits for a promise, in one list with this thread
{
    const n = 6, workers = [], woken = [];
    await new Promise((resolve) => {
        const next = (i) => {
            if (i < n) {
                if (i === 2)
                    Atomics.waitAsync(a, 0, 0).value.then((v) => done(i, v));
                else
                    workers[i].postMessage({ a, id: i, sync: i % 2 === 1 });
                while (i !== 2 && Atomics.load(a, 2) === 0);
                os.sleep(i % 2 === 1 ? 50 : 0);
                Atomics.store(a, 2, 0);
                return next(i + 1);
            }
            one();
        };
        const one = () => assert(Atomics.notify(a, 0, 1), woken.length < n ? 1 : 0);
        const done = (id, how) => {
            assert(how, "ok");
            woken.push(id);
            one();
            if (woken.length === n)
                resolve();
        };
        let ready = 0;
        for (let i = 0; i < n; i++) {
            workers[i] = new os.Worker("./fixture_atomics_wait_async.js");
            workers[i].onmessage = (e) => e.data === "ready" ? ++ready === n && next(0) : done(e.data.id, e.data.how);
        }
    });
    assert(woken.join(), "0,1,2,3,4,5");
    for (const w of workers) {
        w.postMessage({});
        w.onmessage = null;
    }
}
// this thread sleeps until another one notifies it, also for an await outside of functions
{
    const w = new os.Worker("./fixture_atomics_wait_async.js");
    await new Promise((resolve) => w.onmessage = resolve);
    w.onmessage = null;
    w.postMessage({ a, wake: 3 });
    assert(await Atomics.waitAsync(a, 3, 0).value, "ok");
    w.postMessage({});
}
Atomics.waitAsync(a, 0, 0);     // does not keep the program alive
