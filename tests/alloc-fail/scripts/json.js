out = (function () {
    const o = { a: [1, 2.5, -3e9, null, true], b: { c: "x\ny\u4e2d", d: {} }, e: [] };
    for (let i = 0; i < 20; i++) o.e.push({ id: i, name: "item " + i, tags: ["t" + i, "u"] });
    const s = JSON.stringify(o), t = JSON.stringify(o, null, 2), p = JSON.parse(t), q = JSON.parse(s, (k, v) => typeof v === "number" ? v + 1 : v);
    let bad; try { JSON.parse('{"a": [1, 2, }'); } catch (e) { bad = e.name; }
    return s.length + "," + t.length + "," + JSON.stringify(p) .length + q.e[3].id + bad + JSON.stringify({ d: new Date(0), u: undefined, toJSON() { return [this.d]; } }) + p.b.c.length;
})();
