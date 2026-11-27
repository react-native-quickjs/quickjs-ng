/*---
features: [skip-if-tcc]
---*/

import { assert, assertThrows } from "./assert.js"

// A local that holds a value on every path loses its TDZ checks and is promoted to a register.
function allPaths(n) {
    let a = 1;
    if (n > 0) {
        a = a + 1;
    } else {
        a = a + 2;
    }
    let s = 0;
    for (let i = 0; i < 3; i++)
        s += a;
    return s;
}
assert(allPaths(1), 6);
assert(allPaths(0), 9);

// A read before the initialisation still throws.
assertThrows(ReferenceError, () => { x; let x = 1; });
assertThrows(ReferenceError, () => { if (true) { y; let y = 1; } });

// A let a closure captures keeps its cell and its value.
function captured() {
    const f = () => q;
    let q = 5;
    return f();
}
assert(captured(), 5);

// An initialisation on one path only keeps the check on the join.
function partial(n) {
    if (n > 0) {
        let v = 3;
        return v;
    }
    return 0;
}
assert(partial(1), 3);
assert(partial(0), 0);

// A finally block's own let is initialised inside the handler.
function withFinally() {
    let s = 0;
    try {
        s = 1;
    } finally {
        let t = 2;
        s += t;
    }
    return s;
}
assert(withFinally(), 3);

// A switch whose cases declare their own lets.
function sw(x) {
    switch (x) {
    case 0: {
        let a = 1;
        return a;
    }
    default: {
        let b = 2;
        return b;
    }
    }
}
assert(sw(0), 1);
assert(sw(9), 2);
