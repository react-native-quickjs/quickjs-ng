// A top-level await goes through the jobs that are ready before it waits for a timer.
import * as os from "qjs:os";
const late = os.setTimeout(() => {}, 3000), t0 = os.now();
await new Promise(r => os.setTimeout(r, 0));
for (let i = 0; i < 20; i++) await Promise.resolve(i);
const ms = (os.now() - t0) / 1000;
os.clearTimeout(late);
if (ms > 1500) throw new Error("waited for the late timer: " + ms + " ms");
