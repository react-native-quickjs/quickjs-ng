// A name that nothing uses any more waits to be freed, and meanwhile it is found again by its characters: then it has to stay.
// qjs --std -m tests/gc/names-again.js, with QJS_GC_PIECES=20: a stop leaves most of what is dead for later ones.
const N = 20000, TURNS = +(scriptArgs[1] ?? 40), value = new Array(N).fill(undefined), o = {};
let seen = 0;
for (let turn = 1; turn <= TURNS; turn++)
    for (let i = 0; i < N; i++) {
        const name = "a name and its number " + i;      // new characters: only the table of names knows that it is there already
        if (o[name] !== value[i])
            throw new Error(name + " has the value " + o[name] + " instead of " + value[i]);
        if ((i * 7 + turn) % 11 === 0) {
            o[name] = value[i] = turn;
        } else if ((i * 5 + turn) % 13 === 0) {
            delete o[name];
            value[i] = undefined;
        }
        seen += name in o;
    }
let k = 0;
for (const name in o)
    if (o[name] !== value[+name.slice(22)])
        k++;
if (k !== 0 || seen === 0 || Object.keys(o).length !== value.filter((v) => v !== undefined).length)
    throw new Error(k + " names of " + Object.keys(o).length + " are wrong");
console.log("ok");
