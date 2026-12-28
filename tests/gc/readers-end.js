// The thread that reads the heap ends with its runtime, whatever it is doing then: also in the middle of a walk, waiting for what the other thread is to copy.
// qjs --std -m tests/gc/readers-end.js, with QJS_GC_PIECES=20 QJS_GC_THREAD=1 QJS_GC_SMALL=1. Counts the threads of the process, as Linux shows them.
import * as os from "qjs:os";

const N = 60, threads = () => os.readdir("/proc/self/task")[0].length;

function work() {
    const keep = [];
    for (let i = 0; i < 20000; i++) {
        const a = {}, b = { a };
        a.b = b;
        if (i % 9 === 0)
            keep.push(a);
    }
    return keep.length;
}

if (os.Worker.parent) {
    os.Worker.parent.postMessage(work());       // and ends: it listens to nothing
} else {
    const before = threads(), sleep = (ms) => new Promise((resolve) => os.setTimeout(resolve, ms));
    let done = 0;
    for (let i = 0; i < N; i++) {
        const worker = new os.Worker("./readers-end.js");
        await new Promise((resolve) => worker.onmessage = resolve);
        worker.onmessage = null;
        done++;
    }
    let left = threads() - before;
    for (let i = 0; i < 100 && left > 1; i++) {     // one may belong to this runtime by now
        await sleep(100);
        left = threads() - before;
    }
    if (left > 1)
        throw new Error(left + " threads are left of " + done + " runtimes");
    console.log("ok");
}
