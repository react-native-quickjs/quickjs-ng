import { assert } from "./assert.js";

// The array that exec() returns behaves the same whether it is dropped at once, kept across collections or changed.
const show = (m) => JSON.stringify([Array.isArray(m), m.length, m.index, m.input, m.groups === undefined, "groups" in m, Object.keys(m), [...m]]);
const text = (i) => `<${i}:${"ab".repeat(i % 5)}>`;
const re = /<(\d+):((ab)*)(x)?>/;
const want = (i) => {
    const reps = "ab".repeat(i % 5);
    return JSON.stringify([true, 5, 1, "." + text(i), true, true, ["0", "1", "2", "3", "4", "index", "input", "groups"],
                           [text(i), String(i), reps, reps ? "ab" : undefined, undefined]]);
};

// dropped at once, with a field or an element of it kept
let sum = 0;
const parts = [];
for (let i = 0; i < 20000; i++) {
    const m = re.exec("." + text(i));
    sum += m[1].length + m.index;
    if (i % 100 == 0) parts.push(m[2], m.input);
}
assert(sum, 108890);
for (let i = 0; i < 200; i++) {
    assert(parts[2 * i], "");
    assert(parts[2 * i + 1], "." + text(i * 100));
}

// kept in an array, a field, a closure and a map while many others are made
const kept = [], map = new Map(), fs = [], o = {};
for (let i = 0; i < 3000; i++) {
    const m = re.exec("." + text(i));
    if (i % 4 == 0) kept.push(m);
    else if (i % 4 == 1) map.set(i, m);
    else if (i % 4 == 2) fs.push(() => m);
    else o["k" + i] = m;
}
for (let i = 0; i < 3000; i++) {
    const m = i % 4 == 0 ? kept[i / 4] : i % 4 == 1 ? map.get(i) : i % 4 == 2 ? fs[(i - 2) / 4]() : o["k" + i];
    assert(show(m), want(i));
}

// changed
const change = (f) => {
    for (let i = 0; i < 300; i++) {
        const m = re.exec("." + text(4));
        f(m, i);
    }
};
change((m, i) => { m.index = { i }; m.input = [i]; assert(m.index.i + m.input[0], 2 * i); });
change((m, i) => { m[1] = { i }; m[9] = i; assert(m[1].i, i); assert(m.length, 10); assert(m.index, 1); });
change((m, i) => { assert(m.push(i), 6); assert(m.pop(), i); assert(m.shift(), text(4)); assert(m.length, 4); assert(m.input, "." + text(4)); });
change((m, i) => { m.extra = i; assert(Object.keys(m).length, 9); delete m.input; assert(m.input, undefined); assert(m.extra, i); assert(m.index, 1); });
change((m) => { m.length = 1; assert([...m].join(), text(4)); assert(m.index, 1); });
change((m) => { Object.freeze(m); assert(Object.isFrozen(m)); assert(m[1], "4"); });
change((m, i) => { Object.setPrototypeOf(m, { z: i }); assert(m.z, i); assert(m[1], "4"); });
change((m, i) => { Object.defineProperty(m, "index", { get: () => i }); assert(m.index, i); assert(m[0], text(4)); });
change((m) => { m.self = m; m[0] = m; assert(m.self[0], m); });
change((m) => { const [a, b, ...c] = m, d = { ...m }; assert(a + b + c.length + d.index, text(4) + "431"); });
change((m) => { assert(m.concat([1]).length, 6); assert(m.slice(1, 2)[0], "4"); assert(m.map((x) => typeof x).join(), "string,string,string,string,undefined"); });

// up to more captures than a small result has
for (let n = 0; n < 12; n++) {
    const r = new RegExp("(.)".repeat(n) + "$"), s = "abcdefghijklmnop".slice(0, n);
    for (let i = 0; i < 300; i++) {
        const m = r.exec(s);
        assert(m.length, n + 1);
        assert(m.slice(1).join(""), s);
        assert(m.index, 0);
        assert(m.input, s);
    }
}

// sticky and global ones move lastIndex; named groups and indices keep their own fields
for (let i = 0; i < 300; i++) {
    const y = /(\w)(\d)?/y, seen = [];
    let m;
    while ((m = y.exec("a1bc2"))) seen.push(m[0], m[2], m.index, y.lastIndex);
    assert(seen.join(), "a1,1,0,2,b,,2,3,c2,2,3,5");
    m = /(?<p>\w)(?<q>\d)?/d.exec("-a1");
    assert(m.groups.p + m.groups.q + m.indices[0] + m.indices.groups.q, "a11,32,3");
}

// a weak reference to a result
const refs = [];
for (let i = 0; i < 300; i++) refs.push(new WeakRef(re.exec("." + text(i))));
for (const w of refs) assert(w.deref() === undefined || w.deref().length === 5);
