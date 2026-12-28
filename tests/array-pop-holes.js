// pop and shift of an array with holes: the element they take is no hole in most calls, the holes stay where they are.
import { assert } from "./assert.js";

const show = (a) => Array.from({ length: a.length }, (_, i) => (i in a ? String(a[i]) : "-")).join();

function turn(rounds) {
    const h = [];
    let sum = 0;
    for (let i = 0; i < rounds; i++) {
        h[1] = { i };
        assert(h.length, 2);
        assert(0 in h, false);
        sum += h.pop().i;
        assert(h.length, 1);
    }
    return sum;
}
for (let k = 0; k < 20; k++)
    assert(turn(200), 19900);

function walk(take, first) {
    const a = [];
    a[3] = "d"; a[5] = "f"; a[1] = "b"; a[7] = "h";
    if (first)
        a[0] = "a";
    const out = [];
    while (a.length)
        out.push(String(take(a)), show(a));
    assert(0 in a, false);
    a.push(1, 2);
    assert(show(a), "1,2");
    return out.join(" ");
}
for (let k = 0; k < 200; k++) {
    assert(walk((a) => a.pop(), false), "h -,b,-,d,-,f,- undefined -,b,-,d,-,f f -,b,-,d,- undefined -,b,-,d d -,b,- undefined -,b b - undefined ");
    assert(walk((a) => a.shift(), true), "a b,-,d,-,f,-,h b -,d,-,f,-,h undefined d,-,f,-,h d -,f,-,h undefined f,-,h f -,h undefined h h ");
}

// what the prototype has at the place of a hole is seen: by pop as the value, by shift as a value that moves
{
    const a = [, 1, , 3];
    a.length = 3;
    Array.prototype[2] = "p";
    try {
        assert(a.pop(), "p");
        assert(a.length, 2);
        const b = [0, 1, , 3];
        assert(b.shift(), 0);
        assert(Object.keys(b).join(), "0,1,2");
        assert(b[1], "p");
    } finally {
        delete Array.prototype[2];
    }
}

// lengths that cannot change, and arrays that cannot
for (const lock of [(a) => Object.defineProperty(a, "length", { writable: false }), Object.freeze, Object.seal]) {
    for (const how of ["pop", "shift"]) {
        const a = [0, , 2];
        lock(a);
        let threw = false;
        try { a[how](); } catch (e) { threw = e instanceof TypeError; }
        assert(threw, true);
        assert(a.length, 3);
    }
}
{
    const a = Object.preventExtensions([0, , 2]);
    assert(a.pop(), 2);
    assert(show(a), "0,-");
}
{
    class Mine extends Array {}
    const a = new Mine();
    a[2] = "c"; a[0] = "a";
    assert(a.pop(), "c");
    assert(a.shift(), "a");
    assert(show(a), "-");
}
