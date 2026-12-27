import * as os from "qjs:os";
import { assert } from "./assert.js";

// how threads that sleep in Atomics.wait are woken: in the order they came, as many as asked for
const a = new Int32Array(new SharedArrayBuffer(16)), n = 4, workers = [], woken = [];

assert(Atomics.notify(a, 0), 0);
for (let i = 0; i < n; i++) {
    const worker = workers[i] = new os.Worker("./fixture_atomics_wait.js");
    worker.onmessage = (e) => {
        if (e.data === "ready") {
            if (i + 1 === n)
                next(0);
            return;
        }
        woken.push(e.data.id);
        assert(e.data.how, e.data.id === n - 1 ? "timed-out" : "ok");
        if (woken.length === n) {
            assert(woken.slice().sort().join(), "0,1,2,3");
            assert(woken[0], 0);
            for (const w of workers) {
                w.postMessage({});
                w.onmessage = null;
            }
        }
    };
}
function next(i) {
    if (i < n) {
        workers[i].postMessage({ a, id: i, timeout: i === n - 1 ? 300 : 1e300 });
        os.sleep(100);
        return next(i + 1);
    }
    assert(Atomics.notify(a, 1), 0);
    assert(Atomics.notify(a, 0, 0), 0);
    assert(Atomics.notify(a, 0, 1), 1);
    while (Atomics.load(a, 2) < 1);
    os.sleep(400);
    assert(Atomics.notify(a, 0), 2);
}
