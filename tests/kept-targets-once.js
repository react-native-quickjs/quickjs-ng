// Targets of weak references that one job asks for again and again are kept until it ends, and the list of them does not grow with the number of questions.
import * as std from "qjs:std";

const objects = [], refs = [];
for (let i = 0; i < 100; i++) { objects.push({ i }); refs.push(new WeakRef(objects[i])); }
std.gc();
const before = std.getMemoryUsage ? std.getMemoryUsage().malloc_size : 0;
let sum = 0;
for (let k = 0; k < 20000; k++) for (let i = 0; i < 100; i++) sum += refs[i].deref().i;
if (sum !== 20000 * 4950) throw Error("sum " + sum);
objects.length = 0;
std.gc();
for (let i = 0; i < 100; i++) if (refs[i].deref()?.i !== i) throw Error("lost in the job");
if (std.getMemoryUsage && std.getMemoryUsage().malloc_size - before > 1 << 20) throw Error("the list grew");
