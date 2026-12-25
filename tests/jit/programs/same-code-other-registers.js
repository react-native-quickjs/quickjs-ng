const down = (a, b) => b - a, up = (a, b) => a - b;
const div = (a, b) => a / b, vid = (a, b) => b / a;
function pick(a, b, c) { return a[b] + c; }
function kcip(a, b, c) { return b[a] + c; }
let s = 0;
for (let i = 1; i < 300; i++) s += down(i, 2) * 3 + up(i, 7) + div(i, 4) - vid(8, i) + pick([i, 1], 0, 2) + kcip(1, [2, i], 1);
print(s, down(1, 5), up(1, 5), div(1, 4), vid(1, 4));
print([3, 1, 2, 10, 7].sort((a, b) => b - a).join(), [3, 1, 2, 10, 7].sort((a, b) => a - b).join());
