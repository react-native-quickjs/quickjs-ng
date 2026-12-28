/* A for-in asks each proxy on its way for the keys and the prototype once, for the descriptor of a key when it comes to the key, and never for
   `has`. */
import { assert } from "./assert.js";

let log;
function proxy(keys, proto, opt = {}) {
    return new Proxy({}, {
        ownKeys() { log.push("keys"); return keys; },
        getPrototypeOf() { log.push("proto"); return proto; },
        getOwnPropertyDescriptor(t, k) {
            log.push(k);
            return opt.gone === k ? undefined : { value: 1, enumerable: opt.hidden !== k, configurable: true };
        },
        has(t, k) { log.push("has " + k); return true; },
    });
}
function check(o, names, asked, body) {
    log = [];
    const seen = [];
    for (const k in o) {
        seen.push(k);
        body?.(k);
    }
    assert(seen.join(), names);
    assert(log.join(), asked);
}

for (let i = 0; i < 300; i++) {
    check(proxy(["a", "b"], null), "a,b", "keys,proto,a,b");
    check({ __proto__: proxy(["a", "b"], null) }, "a,b", "keys,proto,a,b");
    check({ x: 1, __proto__: { y: 1, __proto__: proxy(["a", "b"], null) } }, "x,y,a,b", "keys,proto,a,b");
    /* an own name hides the one of the proxy, also when it is not enumerable */
    check({ a: 1, __proto__: proxy(["a", "b"], null) }, "a,b", "keys,proto,b");
    check(Object.defineProperty({ __proto__: proxy(["a", "b"], null) }, "a", { value: 1 }), "b", "keys,proto,b");
    /* the proxy hides one, or has it no longer */
    check({ __proto__: proxy(["a", "b"], null, { hidden: "a" }) }, "b", "keys,proto,a,b");
    check({ __proto__: proxy(["a", "b"], null, { gone: "a" }) }, "b", "keys,proto,a,proto,b");
    check(Object.setPrototypeOf([5, 6], proxy(["a", "0"], null)), "0,1,a", "keys,proto,a");
    /* what is deleted in the loop is looked for in the proxy */
    const o = { x: 1, y: 2, z: 3, __proto__: proxy(["a"], null, { gone: "y" }) };
    check(o, "x,z,a", "keys,proto,y,proto,a", k => { if (k === "x") delete o.y; });
    const cut = { x: 1, __proto__: proxy(["a"], null) };
    check(cut, "x", "keys,proto", () => { Object.setPrototypeOf(cut, null); });
    /* without traps */
    const target = { a: 1, b: 2, c: 3 };
    check({ __proto__: new Proxy(target, {}) }, "a,c", "", () => { delete target.b; });
}
