/* The promise of an async function is one of the function's realm, and the job that calls a `then` runs in the realm of that function,
   whoever called or settled. Needs $262.createRealm (run-test262). */
import { assert } from "./assert.js";

if (typeof $262 !== "undefined") {
    const other = $262.createRealm().global;

    // async functions
    for (const f of ["async function () {}", "async () => {}", "({ async m() {} }).m", "async function () { await null; }",
                     "async function () { throw 1; }"]) {
        const p = other.eval(`(${f})`)();

        assert(Object.getPrototypeOf(p) === other.Promise.prototype, true, f);
        assert(p instanceof Promise, false, f);
        p.catch(() => {});
    }
    const mine = async () => {};
    other.f = mine;
    assert(other.eval("f()") instanceof Promise, true);
    // called by a builtin
    assert(Reflect.apply(other.eval("(async function () {})"), undefined, []) instanceof other.Promise, true);
    assert([1].map(other.eval("(async (x) => x)"))[0] instanceof other.Promise, true);
    // what goes wrong before the body is one of the function's realm as well
    await other.eval("(async function ({ a }) {})")(null).then(() => assert(false), (e) => assert(e instanceof other.TypeError, true));

    // a `then` of the other realm: what it is given are functions of that realm
    let args;
    other.keep = (...a) => { args = a; };
    const thenable = other.eval("({ then(a, b) { keep(a, b); a(5); } })");
    assert(await new Promise((ok) => ok(thenable)), 5);
    assert(args.length, 2);
    for (const f of args)
        assert(Object.getPrototypeOf(f) === other.Function.prototype, true);
    // and one of this realm that the other settles with
    args = null;
    const back = { then(...a) { args = a; a[0](6); } };
    other.back = back;
    assert(await other.eval("new Promise((ok) => ok(back))"), 6);
    for (const f of args)
        assert(Object.getPrototypeOf(f) === Function.prototype, true);
}
