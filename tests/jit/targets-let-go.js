// The host calls one function again and again, which gets compiled. What a WeakRef was asked for stays until that job ends, and not longer.
import * as os from "qjs:os";
import * as std from "qjs:std";

const refs = [];
let turn = 0, sum = 0, left = 0, early = 0;
function make() {
    const o = { turn, self: null };
    o.self = o;                 // only the collector frees it
    refs.push(new WeakRef(o));
}
function job() {
    std.gc();
    if (turn > 0 && refs[turn - 1].deref() !== undefined)
        left++;
    for (let i = 0; i < 20000; i++)
        sum = (sum + i) | 0;
    make();
    std.gc();
    if (refs[turn].deref() === undefined)
        early++;
    if (++turn < 100)
        os.setTimeout(job, 0);
    else
        print("left from the job before: " + left + ", gone too early: " + early);
}
os.setTimeout(job, 0);
