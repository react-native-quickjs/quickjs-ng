// The constants at the top of a script are constants of compiled code; and a number is stored over a number without a look at the old value, but only
// where that is a number on every way to the store.
const key = Symbol("key"), other = Symbol("other"), limit = 12, text = "abc", list = [1, 2, 3];
let moving = 1;
function same(a, b, m) { if (!Object.is(a, b)) throw new Error(m + ": " + String(a) + " is not " + String(b)); }

class Box { constructor() { this[key] = 0; this[other] = "s"; this.n = 1; this.m = 0; } }
function turn(b, i) {
    if ((b[key] & 1) !== 0) b.n += limit; else b.n += text.length;
    b[key] |= 2;
    b[key] = (b[key] + 1) & 0xffff;
    b.m = list[i % 3] + moving;
    return b.n + b.m;
}
{
    const b = new Box();
    let sum = 0, want = 0, n = 1, k = 0;
    for (let i = 0; i < 30000; i++) {
        if (i === 20000) moving = 5;
        sum += turn(b, i);
        n += (k & 1) !== 0 ? 12 : 3;
        k = ((k | 2) + 1) & 0xffff;
        want += n + 1 + (i % 3) + (i < 20000 ? 1 : 5);
    }
    same(sum, want, "sum");
    same(b[key], k, "key");
    same(b[other], "s", "other");
}

// a constant without its value yet
function early() { return late + 1; }
let thrown = 0;
for (let i = 0; i < 3000; i++) try { early(); } catch (e) { thrown += e instanceof ReferenceError; }
const late = 41;
same(thrown, 3000, "thrown");
for (let i = 0; i < 3000; i++) same(early(), 42, "late");

// what is stored between two numbers has to be let go: a string, an object, on one of two ways only, or into another object that is the same one
function mix(a, b, c, i, big) {
    let r = a.x + 1;
    a.x = r;
    if (c === 1) a.x = "t" + i + big;
    else if (c === 2) b.x = { i, big };
    else a.y = r;
    a.x = r + 1;
    b.x = r + 2;
    if (c === 3) b.x = [big];
    a.x = i;
    return r;
}
{
    const a = { x: 0, y: 0 }, b = { x: 0, y: 0 };
    let r = 0;
    for (let i = 0; i < 40000; i++) {
        const twin = i & 8 ? a : b;
        r += mix(a, twin, i % 5, i, text);
        same(a.x, i, "a.x");
        same(typeof twin.x, twin === b && i % 5 === 3 ? "object" : "number", "twin");
    }
    same(r, 39999 * 40000 / 2 - 39999 + 40000, "r");
}

// fewer or more arguments than a constant function takes
function takes3(a, b, c) { return (a === undefined ? 1 : a) + (b === undefined ? 10 : b) + (c === undefined ? 100 : c); }
function calls(i) { return takes3(i) + takes3(i, 1) + takes3(i, 1, 2) + takes3(i, 1, 2, 3); }
for (let i = 0; i < 20000; i++) same(calls(i), 4 * i + 110 + 101 + 3 + 3, "calls");
