/* A pattern whose target is a read-only private member throws without reading that object as if it were the iterator. */
import { assert, assertThrows } from "./assert.js";

const log = [];
const o = new Proxy({}, { get(t, k) { log.push(String(k)); return undefined; } });
const cases = [
    () => class { static #r() {} static { [o.#r] = [5]; } },
    () => class { static get #r() { return 1; } static { [o.#r] = [5]; } },
    () => class { static #r() {} static { let z; [z, o.#r] = [5, 6]; } },
    () => class { static #r() {} static { [...o.#r] = [5]; } },
    () => class { static #r() {} static { for (o.#r of [5]) ; } },
    () => class { static #r() {} static { ({ a: o.#r } = { a: 5 }); } },
    () => class { static #r() {} static { ({ ...o.#r } = { a: 5 }); } },
    () => class { static #r() {} static { let z; ({ z, ...o.#r } = { a: 5 }); } },
];
for (const f of cases) {
    assertThrows(TypeError, f);
    assert(log.join(), "", String(f));
}

/* the iterator is closed */
let closed = 0;
const items = { [Symbol.iterator]() { return { next() { return { value: 1, done: false }; }, return() { closed++; return {}; } }; } };
assertThrows(TypeError, () => class { static #r() {} static { [o.#r] = items; } });
assert(closed, 1);
