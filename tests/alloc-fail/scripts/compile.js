out = (function () {
    let s = "let a0 = 1;\n"; for (let i = 1; i < 60; i++) s += `const f${i} = ({ x = ${i}, ...r } = {}) => { switch (x) { case ${i}: return a0 + ${i}; default: for (let j = 0; j < 2; j++) { if (j) continue; } return () => r.y ?? ${i}n; } }; class C${i} { static { this.z = f${i}(); } #q; get q() { return #q in this; } }\n`;
    s += "label: for (const k in { p: 1 }) { while (true) break label; }\n`t${a0}` + f7() + C9.z + (async function* () { await 1; yield 2; }).name + /x/v.source;";
    return eval(s) + "," + new Function("a", "b", "return a ** b")(2, 9);
})();
