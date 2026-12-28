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
function callFree(times) {
    let n = 1;
    n = Math.max(n, 2);

    for (let i = 0; i < times; i++)
        n = (n * 3 + i) | 0;
    return n;
}
callFree(6e7);
function whileLoop(n) {
    let i = Math.max(0, 0), t = 0;

    while (i < n)
        t = (t * 3 + i++) | 0;
    return t;
}
function doLoop(n) {
    let i = Math.max(0, 0), t = 0;

    do
        t = (t * 3 + i++) | 0;
    while (i < n);
    return t;
}
function endless(n) {
    let i = Math.max(0, 0), t = 0;

    for (;;) {
        t = (t * 3 + i++) | 0;
        if (i > n) return t;
    }
}
whileLoop(2e7);
doLoop(2e7);
endless(2e7);
