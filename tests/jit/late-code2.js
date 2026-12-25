/* A loop whose call window shares registers with an open iterator of the same function: the argument is new on every pass. */
function f(a) { a.push(1); return a.length; }
{
    const out = [];
    for (const k in { a: 1, b: 2 }) for (const m of [0, 1]) { const { x = k, ...r } = { y: m }; out.push(x + r.y); }
    let s = 0;
    for (let i = 0; i < 20000; i++) s += f([]);
    for (const k of [1, 2]) out.push(k, [...out.slice(0, 2)].join());
    let t = 0;
    for (let i = 0; i < 20000; i++) t += f([i, i]);
    print(s, t, out.join());
}
