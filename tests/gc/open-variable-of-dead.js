// A closure in a cycle dies while the function whose variable it holds still runs: the variable goes with the closure, and the frame gets another one.
let sum = 0, keep = [];
function make(i) {
    let x = { i }, y = i;
    (function () {
        let g = () => x.i + y;
        g.self = g;
        sum += g();
    })();
    for (let k = 0; k < 40; k++)
        keep[k % 7] = { k, a: [k, { k }] };
    x = { i: i + 1 };
    const later = () => x.i + y;
    return later();
}
let all = 0;
for (let i = 0; i < 3000; i++)
    all += make(i);
if (sum !== 8997000 || all !== 9000000)
    throw new Error("got " + sum + " and " + all);
