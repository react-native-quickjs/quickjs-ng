// What a list in brackets spreads after holes goes behind them, whatever the length of what is spread.
const lists = [[], [1], [1, 2], [1, 2, 3, 4, 5, 6, 7, 8, 9, 10], new Set([1, 2]), "ab"];
const forms = [(b) => [, ...b], (b) => [, , , ...b, , ], (b) => [1, , ...b], (b) => [...b, , ...b], (b) => [1, 2, ...b, 3], (b) => [, ...[7, 8], ...b], (b) => [, , ...[1, ...b]]];
const seen = new Map();
for (let k = 0; k < 6000; k++) {
    for (let i = 0; i < forms.length; i++) {
        const w = k < 5000 ? 2 : k % lists.length, r = forms[i](lists[w]);
        const t = r.length + ":" + Object.keys(r).join() + ":" + r.join("|"), key = i + "/" + w;
        if (seen.has(key) && seen.get(key) !== t) throw new Error(`${forms[i]} of ${lists[w]}: ${t}, was ${seen.get(key)}`);
        seen.set(key, t);
    }
}
console.log([...seen].map(([k, v]) => k + " " + v).join("\n"));
