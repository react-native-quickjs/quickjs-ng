function spin(ms) {
    let n = 0;
    for (const end = Date.now() + ms; Date.now() < end; )
        for (let i = 0; i < 1000; i++)
            n += i % 3;
    return n;
}
function short() { return spin(40); }
function long() { return spin(160); }
function native() {
    const a = Array.from({ length: 200000 }, (_, i) => (i * 7919) % 200003 + "");
    return a.sort().length;
}
function allocates() {
    const kept = [];
    for (let i = 0; i < 40000; i++)
        kept.push({ i, text: "number " + i });
    return kept;
}
function deep(n) { return n === 0 ? spin(20) : deep(n - 1); }
short();
long();
native();
globalThis.kept = allocates();
deep(40);
