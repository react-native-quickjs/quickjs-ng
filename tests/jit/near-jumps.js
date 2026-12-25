// Many functions of branches: short jumps with a distance near the longest they have, some with another jump straight behind them.
let seed = 99;
const pick = n => (seed = (seed * 1103515245 + 12345) & 0x7fffffff, (seed >> 8) % n);
const test = () => ["v > 3", "w.p === i", "v === b", "i & 1", "w === o[1]", "s === w.s", "typeof w.s === 'string'", "r < c"][pick(8)];
const cond = () => [test(), `${test()} || ${test()}`, `${test()} && ${test()}`, `(${test()} || ${test()}) && ${test()}`][pick(4)];
const work = () => [`r = (r + ${pick(3000)}) | 0; `, "x += v; ", "w.p = r & 255; ", "r ^= w.p; ", "r++; "][pick(5)];
function block(depth) {
    let q = "";
    for (let k = 1 + pick(4); k > 0; k--)
        q += depth === 0 || pick(3) === 0 ? work() :
            [`if (${cond()}) { ${block(depth - 1)} } `, `if (${cond()}) { ${block(depth - 1)} } else { ${block(depth - 1)} } `,
             `if (${cond()}) continue; `, `r += ${cond()} ? ${pick(9)} : ${pick(900)}; `][pick(4)];
    return q;
}
const a = [0, 1, 2, 3, 4, 5, 6, 7];
let all = 0;
for (let n = 0; n < 200; n++) {
    const f = new Function("a", "b", "c", "o", "s", `let r = 0, x = 0.5; for (let i = 0; i < 300; i++) { const v = a[i & 7], w = o[i & 3]; ${block(4)} } return r + x;`);
    for (let t = 0; t < 14; t++)
        all = (all * 31 + f(a, 1, 9, [{ p: 1, s: "a" }, { p: 2, s: "b" }, { p: 3, s: "c" }, { p: 4, s: "a" }], "a")) % 1000003;
}
print(all);
