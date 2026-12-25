// Compiled code that makes the homes of variables which closures share: the closures of one turn see one variable, those of another turn another.
function counters(n) {
    const out = [];
    for (let i = 0; i < n; i++) {
        let c = i, last;
        out.push({ add: d => { last = d; return c += d; }, get: () => c, last: () => last });
    }
    return out;
}

function forEach(list, f) {
    for (let i = 0; i < list.length; i++)
        f(list[i], i);
}

function sum(list) {
    let all = 0, text = "";
    forEach(list, (o, i) => {
        all += o.add(i);
        if (o.last() !== i)
            text += "!";
    });
    forEach(list, o => { all += o.get(); });
    return all + text;
}

let want = null;
for (let t = 0; t < 3000; t++) {
    const got = sum(counters(9));
    if (want === null)
        want = got;
    if (got !== want || got !== "144")
        throw new Error(`${t}: ${got}`);
}
print(want);
