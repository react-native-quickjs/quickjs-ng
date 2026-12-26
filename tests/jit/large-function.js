// a function of more than 16 KB of bytecode, with places to go back to far behind that: thrown values, open iterators, inlined calls
function big() {
    const line = [];
    for (let i = 0; i < 900; i++) line.push(`case ${i}: r = (r * ${i % 13 + 3} + a[${i % 5}] + ${i}) | 0; break;`);
    return `
    function thrower(v, k) { if (k % 97 === 0) throw new Error("k" + k); return v + k; }
    function* some(n) { try { for (let i = 0; i < n; i++) yield i; } finally { closed++; } }
    let closed = 0;
    function f(a, k) {
        let r = k, log = 0;
        switch (k % 900) { ${line.join("\n")} default: r = -1; }
        for (const x of a) r = (r + x) | 0;
        try { r = thrower(r, k); } catch (e) { r = e.message.length; log |= 1; } finally { log |= 2; }
        for (const x of some(5)) { if (x === 3) break; r = (r ^ x) | 0; }
        try { for (const x of some(4)) { if (x === 2 && k % 31 === 0) thrower(0, 0); r += x; } } catch (e) { log |= 4; r += e.message.length; }
        const [p, q = 7] = [r, k % 3 ? k : undefined];
        return p + q * 2 + log;
    }
    let sum = 0;
    for (let k = 0; k < 6000; k++) sum = (sum * 31 + f([k, 2, 3, k & 7, 5], k)) | 0;
    return sum + ":" + closed;`;
}
const r = new Function(big())();
(typeof print === "function" ? print : console.log)(r);
