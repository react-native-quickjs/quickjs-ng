// a push that compiled code seldom comes to, into an array of ints: nothing of its neighbours in memory changes
function rare(a, v, n) { let s = 0; for (let i = 0; i < n; i++) { s = (s + i) & 0xffff; if ((i & 255) === 200) a.push(v); } return s; }
const sum = (a) => { let s = 0; for (let i = 0; i < a.length; i++) s += a[i]; return s; };
for (let r = 0; r < 60; r++) {
    const all = [];
    for (let j = 0; j < 12; j++) { const a = []; for (let k = 0; k < 200; k++) a.push(k); all.push(a); }
    for (let k = 0; k < 6; k++) for (let j = 0; j < 12; j += 2) rare(all[j], 7, 4000);
    for (let j = 0; j < 12; j++) {
        const more = j & 1 ? 0 : 90;
        if (all[j].length !== 200 + more || sum(all[j]) !== 19900 + 7 * more) throw Error("array " + j + " of round " + r + ": " + sum(all[j]));
    }
}
print("rare push ok");
