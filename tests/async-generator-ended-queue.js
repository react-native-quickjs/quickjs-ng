/* Requests that wait in the queue of an async generator when it ends are all answered, in order. */
import { assert } from "./assert.js";

const make = () => (async function* () { yield 1; return 3; })();
const same = async (requests, want) => {
    let got;
    Promise.allSettled(requests).then((list) => {
        got = list.map((r) => r.status === "rejected" ? "!" + r.reason : r.value.value + (r.value.done ? "." : "")).join();
    });
    for (let i = 0; i < 50 && got === undefined; i++)
        await null;
    assert(got, want);
};

let a = make();
await same([a.next(), a.next(), a.next(), a.next()], "1,3.,undefined.,undefined.");
a = make();
await same([a.next(), a.next(), a.next(), a.return(5), a.next()], "1,3.,undefined.,5.,undefined.");
a = make();
await same([a.next(), a.next(), a.throw(5), a.next(), a.throw(6)], "1,3.,!5,undefined.,!6");
a = make();
await same([a.return(5), a.return(6), a.next(), a.return(Promise.reject(7)), a.return(8)], "5.,6.,undefined.,!7,8.");
a = make();
await same([a.throw(1), a.return(2), a.throw(3), a.next()], "!1,2.,!3,undefined.");
await same([a.next(), a.return(4), a.next()], "undefined.,4.,undefined.");
const poisoned = Promise.resolve();
Object.defineProperty(poisoned, "constructor", { get() { throw "c"; } });
a = make();
await same([a.return(poisoned), a.return(9), a.next()], "!c,9.,undefined.");
const thrower = (async function* () { yield 1; throw "t"; })();
await same([thrower.next(), thrower.next(), thrower.next(), thrower.return(2)], "1,!t,undefined.,2.");
