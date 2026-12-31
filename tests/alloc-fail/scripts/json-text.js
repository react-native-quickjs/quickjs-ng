// JSON.parse of text of 16-bit characters, of text that is put together, and names that are parts of a longer string
{
    const rows = [];
    for (let i = 0; i < 4; i++) rows.push({ id: i, name: "n\u20ac" + i, tags: ["a", "b\n"], in: { x: i / 4, y: -i, long: "l".repeat(40) } });
    const wide = JSON.parse(JSON.stringify([JSON.stringify({ rows, "\u20ac": "\u00e9", big: "z".repeat(1500) })]))[0];
    const v = JSON.parse(wide), w = JSON.parse("[" + wide + "," + wide + "]");
    if (v.rows.length !== 4 || v.rows[3].in.x !== 0.75 || w[1].big !== v.big || JSON.stringify(w[0]) !== wide) throw Error("values");
    const o = {}, text = "k".repeat(3000);
    o[text.slice(1, 1500)] = 1;
    if (Object.keys(o)[0].length !== 1499) throw Error("name");
    let vars = "";
    for (let i = 0; i < 40; i++) vars += `let v${i} = ${i};`;
    if (new Function(vars + "return v0 + v39")() !== 39) throw Error("variables");
}
