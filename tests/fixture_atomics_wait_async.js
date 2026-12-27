import * as os from "qjs:os";

os.Worker.parent.onmessage = async (e) => {
    const { a, id, sync, wake } = e.data;
    if (wake !== undefined) {
        os.sleep(50);
        while (Atomics.notify(a, wake) === 0);
    } else if (id === undefined) {
        os.Worker.parent.onmessage = null;
    } else {
        const p = sync ? undefined : Atomics.waitAsync(a, 0, 0);
        Atomics.store(a, 2, 1);
        os.Worker.parent.postMessage({ id, how: sync ? Atomics.wait(a, 0, 0) : await p.value });
    }
};
os.Worker.parent.postMessage("ready");
