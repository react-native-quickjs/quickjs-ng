// Promise.all and allSettled: the order of what runs, rejections, thenables, changed `then`, `constructor` and species, subclasses.
const out = typeof print === "function" ? print : console.log;
const log = [], say = x => log.push(x);
async function main() {
    for (let n = 0; n < 40; n++) { const a = Array.from({ length: n }, (_, i) => i % 3 ? Promise.resolve(i) : i % 2 ? new Promise(r => Promise.resolve().then(() => r(i))) : i); const v = await Promise.all(a); if (v.length !== n || v.some((x, i) => x !== i)) throw Error("values " + v); }
    const p = Promise.all([Promise.resolve(1).then(v => (say("a"), v)), new Promise(r => { say("sync"); r(2); }), { then(r) { say("thenable"); r(3); } }]); p.then(v => say("all " + v)); Promise.resolve().then(() => say("t1")).then(() => say("t2")).then(() => say("t3")).then(() => say("t4")).then(() => say("t5")); await p;
    try { await Promise.all([Promise.resolve(1), Promise.reject(Error("no")), Promise.reject(Error("second"))]); } catch (e) { say("rejected " + e.message); }
    say(JSON.stringify(await Promise.allSettled([1, Promise.reject("x"), Promise.resolve({ y: 1 })])));
    say(String(await Promise.any([Promise.reject(1), Promise.resolve(2)]))); try { await Promise.any([Promise.reject(1)]); } catch (e) { say(e.constructor.name + e.errors); }
    const own = Promise.resolve(5); own.then = function (a, b) { say("own then " + a.length + a.name + "."); return Promise.prototype.then.call(this, a, b); }; say("own " + await Promise.all([own, own]));
    class Sub extends Promise { static made = 0; constructor(f) { super(f); Sub.made++; } } const s = Sub.all([Sub.resolve(1), 2]); say("sub " + (s instanceof Sub) + (await s) + Sub.made); say("mixed " + await Promise.all([Sub.resolve(7)]) + Sub.made);
    const then = Promise.prototype.then; let n = 0; Promise.prototype.then = function (a, b) { n++; return then.call(this, a, b); }; const q = Promise.all([Promise.resolve(1), Promise.resolve(2)]); Promise.prototype.then = then; say("patched " + n + " " + await q);
    const sp = Object.getOwnPropertyDescriptor(Promise, Symbol.species); let asked = 0; Object.defineProperty(Promise, Symbol.species, { configurable: true, get() { asked++; return this; } }); const z = Promise.all([Promise.resolve(1), Promise.resolve(2)]); Object.defineProperty(Promise, Symbol.species, sp); say("species " + asked + " " + await z);
    const c = Promise.prototype.constructor; Promise.prototype.constructor = Sub; const m = Sub.made, w = Promise.all([Promise.resolve(1)]); Promise.prototype.constructor = c; say("constructor " + (Sub.made - m)); await w;
    let closed = 0; try { await Promise.all({ *[Symbol.iterator]() { try { yield 1; throw Error("in it"); } finally { closed++; } } }); } catch (e) { say(e.message + closed); }
    let t = 0; for (let i = 0; i < 3000; i++) { const v = await Promise.all([i, Promise.resolve(i + 1), Promise.resolve([i])]); t += v[0] + v[1] + v[2][0]; } say(t);
    const never = Promise.all([new Promise(() => {}), Promise.resolve(1)]); say(typeof never.then);
}
main().then(() => { for (const l of log) out(String(l)); }, e => out("FAIL " + e + e.stack));
