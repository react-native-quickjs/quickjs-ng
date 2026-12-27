// Stores in a loop that needs more registers than there are, of values whose kind is not known: numbers go straight into memory, and what is counted,
// what is replaced by it, holes and frozen objects still have to come out right.
function copy(a, b, x, y, x0, y0, n, o) {
    let i, j, s = 0, p = 1, q = 2, r = 3, u = 4, w = 5, m = 6;
    for (j = 0; j < 3; j++) {
        for (i = 0; i < n; i++) {
            x[i] = x0[i];
            y[i] = y0[i];
            o.last = x0[i];
            o.other = y0[i];
            s = s + p | 0; p = p + q | 0; q = q ^ r; r = r + u | 0; u = u + w | 0; w = w + m | 0; m = m + a + b + i | 0;
        }
    }
    return [s, p, q, r, u, w, m].join();
}
const N = 60;
const make = f => Array.from({ length: N }, (_, i) => f(i));
const kinds = [
    () => make(i => i), () => make(i => i + 0.5), () => make(i => "s" + i), () => make(i => ({ i })), () => make(i => i % 2 ? i : { i }),
    () => make(i => i % 3 ? null : -i / 7), () => make(i => i % 7 ? undefined : 10n ** 30n), () => make(i => i % 5 ? true : [i]),
];
const text = v => typeof v === "bigint" ? v + "n" : typeof v === "object" && v ? JSON.stringify(v) : String(v);
for (let turn = 0; turn < 30; turn++) {
    copy(1, 2, make(() => 0), make(() => 0), kinds[0](), kinds[1](), N, { last: 0, other: 0 });
    copy(1, 2, make(() => 0), make(() => 0), kinds[1](), kinds[0](), N, { last: 0, other: 0 });
}
for (const from of kinds)
    for (const to of kinds) {
        const x = to(), y = from(), x0 = from(), y0 = to(), o = { last: {}, other: "x" };
        const r = copy(1, 2, x, y, x0, y0, N, o);
        const w = x.map((v, i) => v === x0[i] && y[i] === y0[i]).every(v => v);
        print(r, w, text(o.last), text(o.other), text(x[14]), text(y[15]));
    }
{
    const x = [1, , 3], y = [1, 2, 3];
    Object.defineProperty(Array.prototype, 1, { set(v) { print("setter", v); }, get() { return "hole"; }, configurable: true });
    copy(0, 0, x, y, [7, 8, 9], ["a", {}, 1.5], 3, {});
    delete Array.prototype[1];
    print(x.length, 1 in x, x[0], x[2], text(y[1]));
}
{
    const o = Object.freeze({ last: 1, other: 2 });
    try {
        copy(0, 0, [0], [0], [5], [6], 1, o);
    } catch (e) {                       // only where the file is read as strict code
        if (!(e instanceof TypeError))
            throw e;
    }
    print(o.last, o.other);
}
