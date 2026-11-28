/*---
features: [skip-if-tcc]
---*/

import { assert } from "./assert.js"

// A constructor's field stores must be correct both on the object a direct construct made (the class layout's final shape)
// and on the shapes a subclass's super() or Reflect.construct builds, and when the assignment order differs on one path.
class Base {
    constructor(a, b) {
        this.a = a;
        this.b = b;
    }
    sum() {
        return this.a + this.b;
    }
}
class Sub extends Base {
    constructor(a, b, c) {
        super(a, b);
        this.c = c;
    }
    sum() {
        return super.sum() + this.c;
    }
}
class Ord {
    constructor(a, b, flip) {
        if (flip) {
            this.y = b;
            this.x = a;
        } else {
            this.x = a;
            this.y = b;
        }
    }
}

function make(n) { return new Base(n, n + 1); }
function makeSub(n) { return new Sub(n, n + 1, n + 2); }
function reflect(n) { return Reflect.construct(Base, [n, n + 1]); }
function reflectSub(n) { return Reflect.construct(Sub, [n, n + 1, n + 2]); }
function makeOrd(a, b, f) { return new Ord(a, b, f); }

let s = 0;
for (let i = 0; i < 500; i++) {
    const b = make(i);
    const sb = makeSub(i);
    const rb = reflect(i);
    const rsb = reflectSub(i);
    const o = makeOrd(i, i + 1, (i & 1) === 1);
    assert(b.sum(), i + i + 1);
    assert(sb.sum(), i + i + 1 + i + 2);
    assert(rb.sum(), i + i + 1);
    assert(rsb.sum(), i + i + 1 + i + 2);
    assert(o.x + o.y, i + i + 1);
    s += b.sum() + sb.sum() + rb.sum() + rsb.sum() + o.x + o.y;
}
assert(s > 0);
