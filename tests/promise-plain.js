/* What a promise is asked for while another follows it: `then`, `constructor` and Symbol.species, each changed after many promises went the short way. */
const log = [];
const follow = () => new Promise(r => r(Promise.resolve(1))).then(v => v);
const P = Promise.prototype, then = P.then, species = Object.getOwnPropertyDescriptor(Promise, Symbol.species);
async function run() {
    for (let i = 0; i < 200; i++) await follow();
    let n = 0;
    P.then = function (a, b) { n++; return then.call(this, a, b); };
    await follow();
    log.push(n);
    P.then = then;
    for (let i = 0; i < 200; i++) await follow();
    log.push(n);
    let m = 0;
    Object.defineProperty(Promise, Symbol.species, { get() { m++; return this; }, configurable: true });
    await follow();
    log.push(m);
    Object.defineProperty(Promise, Symbol.species, species);
    for (let i = 0; i < 200; i++) await follow();
    log.push(m);
    let k = 0;
    Object.defineProperty(P, 'constructor', { get() { k++; return Promise; }, configurable: true });
    await follow();
    log.push(k);
    Object.defineProperty(P, 'constructor', { value: Promise, writable: true, configurable: true });
    for (let i = 0; i < 200; i++) await follow();
    log.push(k);
}
run().then(() => (globalThis.print || console.log)(log.join()));
