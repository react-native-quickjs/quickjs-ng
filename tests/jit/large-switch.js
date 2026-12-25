// One function with a very long switch over symbols, and other functions built into its branches: it is compiled like any other.
const N = 150;
const ops = [];
for (let i = 0; i < N; i++)
    ops.push(Symbol("op" + i));

let text = "switch (inst.op) {\n";
for (let i = 0; i < N; i++) {
    text += `case ops[${i}]: switch (inst.args.length) {\n`;
    for (let n = 1; n < 4; n++) {
        text += `case ${n}: `;
        for (let k = 0; k < n; k++)
            text += `visit(inst, ${k}, f, ${(i + k) % 3}, ${(i * 7 + k) % 5}); `;
        text += "break;\n";
    }
    text += "default: throw new Error('args'); } break;\n";
}
text += "default: throw new Error('op'); }";
const visit = (inst, k, f, role, width) => { const got = f(inst.args[k], role, width); if (got !== undefined) inst.args[k] = got; };
const each = new Function("ops", "visit", `return function each(inst, f) { ${text} };`)(ops, visit);

let sum = 0;
const insts = [];
for (let i = 0; i < 60; i++)
    insts.push({ op: ops[i * 7 % N], args: [i, i + 1, i + 2].slice(0, 1 + i % 3) });
for (let t = 0; t < 1500; t++)
    for (const inst of insts)
        each(inst, (arg, role, width) => { sum = (sum * 3 + arg + role * 10 + width) % 1000003; return t % 100 === 0 ? arg + 1 : undefined; });
print(sum);
