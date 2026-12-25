// A builtin used as the callback of another builtin returns a new object that is
// stored directly: the objects stay alive while others are allocated.
function assert(actual, expected, message) {
    if (actual !== expected)
        throw Error(message + ": got |" + actual + "|, expected |" + expected + "|");
}

function allocate(n) {
    let o;
    for (let i = 0; i < n; i++)
        o = { a: i, b: [i] };
    return o;
}

const list = [];
for (let i = 0; i < 40; i++)
    list.push("x" + i + "y");

for (let round = 0; round < 10; round++) {
    const matches = list.map(RegExp.prototype.exec, /\d+/);
    const from = Array.from(list, RegExp.prototype.exec, /\d+/);
    const step = [][Symbol.iterator].call(list);
    const steps = list.map(step.next, step);
    const entry = new Map(list.map((x, i) => [i, x])).entries();
    const entries = list.map(entry.next, entry);
    const gen = (function* () { yield* list; })();
    const yields = list.map(gen.next, gen);
    allocate(60000);
    for (let i = 0; i < list.length; i++) {
        assert(matches[i][0], String(i), "map of exec");
        assert(from[i][0], String(i), "Array.from of exec");
        assert(steps[i].value, list[i], "map of an array iterator's next");
        assert(entries[i].value[1], list[i], "map of a Map iterator's next");
        assert(yields[i].value, list[i], "map of a generator's next");
    }
}
