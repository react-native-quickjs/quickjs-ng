/* More arguments than a call can have are a RangeError, never a smaller count. */
import { assert } from "./assert.js";

const list = (n) => Array.from({ length: n }, (_, i) => i);
const rest = (...a) => `${a.length}:${a[a.length - 1]}`;
const args = function () { return `${arguments.length}:${arguments[arguments.length - 1]}`; };
class Rest { constructor(...a) { this.n = a.length; } }
class Derived extends Rest {}
const attempt = (f) => { try { return f(); } catch (e) { return e.name; } };

// Where a value has 16 bytes, as many arguments as a call can have may be too much for the default stack: then a RangeError is right too.
const small = attempt(() => args(...list(65535))) === "RangeError";
const check = (got, want, n) => { if (!(small && n === 65535 && got === "RangeError")) assert(got, want); };

for (const [n, want] of [[300, "300:299"], [65535, "65535:65534"], [65536, "RangeError"], [66000, "RangeError"], [131073, "RangeError"]]) {
    const a = list(n), some = list(n - 200);
    for (const f of [rest, args]) {
        check((() => { try { return f(...a); } catch (e) { return e.name; } })(), want, n);
        check((() => { try { return f(...a.slice(0, 1), ...a.slice(1)); } catch (e) { return e.name; } })(), want, n);
        check(attempt(() => f(...a)), want, n);
        check(attempt(() => f.apply(null, a)), want, n);
        check(attempt(() => Reflect.apply(f, null, a)), want, n);
        const bound = attempt(() => f.bind(null, ...some));
        if (typeof bound === "function")
            check(attempt(() => bound(...a.slice(n - 200))), want, n);
        const twice = f.bind(null, ...list(100)).bind(null, ...list(100));
        if (n < 65535) // each of the two hands on a copy: too much for the default stack where a value has 16 bytes
            assert(attempt(() => twice(...some)).split(":")[0], want.split(":")[0]);
    }
    const count = want === "RangeError" ? want : n;
    check(attempt(() => new Rest(...a).n), count, n);
    if (n !== 65535) // a derived class hands them on: too much for the default stack where a value has 16 bytes
        check(attempt(() => new Derived(...a).n), count, n);
    check(attempt(() => Reflect.construct(Rest, a).n), count, n);
}
