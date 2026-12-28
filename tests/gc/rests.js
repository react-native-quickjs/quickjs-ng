// A program that has stopped gives back what it does not use, when its host calls JS_RunGCPieces again after the time that it is told: garbage in cycles and other
// garbage is gone within about a second, then there is nothing more to do, and the memory of the process has come down. Then the program goes on, and stops again.
// gc-run tests/gc/rests.js x 0 with QJS_GC_PIECES=1000, with QJS_GC_LOCAL=0 or 1, with and without QJS_GC_THREAD=25 QJS_GC_READ_MB=1
const { idle, heap } = dom, now = () => os.now() / 1000;
const rss = () => { const f = std.open("/proc/self/statm", "r"); if (!f) return 0; const v = f.readAsString().split(" ")[1] * 4096; f.close(); return v; };
const MB = 1048576, bad = [];
const live = [];
for (let i = 0; i < 30000; i++) live.push({ i, name: "n" + i, list: [i, i + 1] });
function work() {
    let keep = [];
    for (let k = 0; k < 40; k++) {
        const a = [];
        for (let i = 0; i < 2000; i++) { const o = { i, me: null, data: [i, k] }; if (i & 1) o.me = o; a.push(o); }
        keep.push(a);
    }
    keep = null;
}
for (let round = 0; round < 3; round++) {
    work();
    const h0 = heap(), t0 = now();
    let calls = 0, wait, busy = 0;
    for (;;) {
        const t = now();
        wait = idle(1);
        busy += now() - t;
        if (wait < 0 || ++calls === 3000) break;
        if (wait > 0) os.sleep(wait);
    }
    const h1 = heap(), ms = now() - t0, r1 = rss();
    std.gc();                       // what is alive
    const h2 = heap();
    print(`round ${round}: ${calls} calls in ${ms.toFixed(0)} ms, ${busy.toFixed(1)} ms of work; heap ${(h0 / MB).toFixed(1)} -> ${(h1 / MB).toFixed(1)} MB, alive ${(h2 / MB).toFixed(1)}; resident ${(r1 / MB).toFixed(1)} MB`);
    if (wait >= 0) bad.push("no end");
    if (h1 > h2 * 1.1 + MB / 2) bad.push("garbage is left");
    if (ms > 3000) bad.push("too slow");
    if (calls > 1500) bad.push("too many calls");
}
if (bad.length) throw Error(bad.join(", "));
print("ok");
