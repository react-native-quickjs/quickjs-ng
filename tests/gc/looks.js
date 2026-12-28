// gc-run looks.js x 0: a debugger looks at the heap while a collection is under way: it sees all that lives, and knows what is old.
class Live { constructor(i) { this.i = i; this.other = null; } }
class Dead { constructor(i) { this.i = i; this.other = null; } }
const N = 3000, live = [], met = new Map(), wrong = [];
let sum = 0;
for (let i = 0; i < N; i++) live.push(new Live(i));
for (let i = 0; i < N; i++) live[i].other = live[(i + 1) % N];
function garbage(n) {
    for (let i = 0; i < n; i++) { const a = new Dead(i), b = new Dead(-i); a.other = b; b.other = a; }
}
const others = [];
function instances() {
    const s = JSON.parse(dom.look(0)), f = s.snapshot.meta.node_fields, name = f.indexOf("name"), type = f.indexOf("type");
    const object = s.snapshot.meta.node_types[type].indexOf("object"), at = s.strings.indexOf("Live");
    let n = 0;
    for (let i = 0; i < s.nodes.length; i += f.length) n += s.nodes[i + name] === at && s.nodes[i + type] === object;
    return n;
}
std.gc();
const all = instances();
if (all < N) wrong.push("only " + all + " at rest");
for (let round = 0; round < 300 && wrong.length < 5; round++) {
    const kind = round % 20 === 19 ? 1 : [0, 2, 3][round % 3], k = round * 37 % N, o = live[k];       // 1 runs a full collection itself
    for (let i = 0; i < 40; i++) others.push({ i, at: others.length });       // the heap grows, so a search begins
    if (others.length > 20000) others.length = 0;
    garbage(3000 + round % 11 * 1200);
    for (let i = round % 13 * 15000; i > 0; i--) sum = (sum + i) | 0;        // the search goes on, by another phase each time
    const state = dom.reader(7) + "/" + dom.reader(6), say = what => wrong.push(`round ${round}, state ${state}: ${what}`);
    met.set(state + " " + kind, 1);
    if (kind === 0) {
        const n = instances();
        if (n !== all) say(n + " of " + all + " in the snapshot");
    } else if (kind === 1) {
        const n = dom.look(1, Live.prototype).length;
        if (n !== N) say(n + " of " + N + " were found");
    } else if (kind === 2) {
        if (dom.look(2, o) !== o) say("the number of an object leads elsewhere");
    } else {
        // the old object gets a new holder before it is written to
        if (!dom.look(3, () => { const box = { o }; box.o.i = -5; })) say("a write to an old object was let through");
        if (o.i !== k) say("an old object was changed");
        if (dom.look(3, () => { const box = { o, n: 0 }; box.n = box.o.i + 1; return box; })) say("a write to a new object was stopped");
    }
}
for (let i = 0; i < N; i++) if (live[i].i !== i || live[i].other !== live[(i + 1) % N]) wrong.push("object " + i);
if (wrong.length) { print(wrong.join("\n")); throw Error("FAIL"); }
print("ok, looked in " + met.size + " states: " + [...met.keys()].sort().join(", "));
