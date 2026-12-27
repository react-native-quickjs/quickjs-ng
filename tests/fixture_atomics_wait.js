import * as os from "qjs:os";
import { assert } from "./assert.js";

const own = new Int32Array(new SharedArrayBuffer(8));
assert(Atomics.wait(own, 0, 1), "not-equal");
assert(Atomics.wait(own, 0, 0, 5), "timed-out");
assert(Atomics.wait(own, 0, 0, -1), "timed-out");
os.Worker.parent.onmessage = (e) => {
    const { a, id, timeout } = e.data;
    if (id === undefined)
        return void (os.Worker.parent.onmessage = null);
    const how = Atomics.wait(a, 0, 0, timeout);
    os.Worker.parent.postMessage({ id, how, order: Atomics.add(a, 2, 1) });
};
os.Worker.parent.postMessage("ready");
