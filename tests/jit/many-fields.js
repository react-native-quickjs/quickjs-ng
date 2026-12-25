// Objects of inlined classes with 15 to 34 fields: made with room for all of them, and right when more are added than there is room for.
function make(n, more) {
    const names = Array.from({ length: n }, (_, i) => "f" + i), half = n >> 1;
    return new Function(`
        class Base { constructor(a) { ${names.slice(0, half).map((f, i) => `this.${f} = ${i % 3 ? i : "a + " + i};`).join(" ")} } first() { return this.f0; } }
        class Mid extends Base { constructor(a, b) { super(a); ${names.slice(half).map((f, i) => `this.${f} = ${i % 4 ? i + half : "b"};`).join(" ")} } }
        class Last extends Mid { constructor(a) { super(a, { v: a }); this.next = undefined; this.prev = undefined; } }
        return function (count) {
            let last, sum = 0;
            for (let i = 0; i < count; i++) {
                const o = new Last(i);
                if (i % 5 === 0) { ${Array.from({ length: more }, (_, i) => `o.x${i} = i + ${i};`).join(" ")} }
                if (last) { last.next = o; o.prev = last; }
                last = i % 50 ? o : undefined;
                sum += o.first() + o.f${n - 1 - ((n - 1 - half) % 4 ? 0 : 1)} + o.f${half}.v + Object.keys(o).length + (i % 5 === 0 ? ${more ? "o.x" + (more - 1) : 0} : 0);
            }
            return sum;
        };`)();
}
function expected(n, more, count) {
    const half = n >> 1, k = n - 1 - ((n - 1 - half) % 4 ? 0 : 1);
    let sum = 0;
    for (let i = 0; i < count; i++)
        sum += i + k + i + n + 2 + (i % 5 === 0 ? more + (more ? i + more - 1 : 0) : 0);
    return sum;
}
for (const n of [15, 16, 17, 21, 28, 29, 30, 31, 32, 34])
    for (const more of [0, 1, 14]) {
        const f = make(n, more);
        for (const count of [10, 3000, 20000]) {
            const got = f(count), want = expected(n, more, count);
            if (got !== want)
                throw new Error(n + " fields and " + more + ": " + got + ", not " + want);
        }
    }
print("ok");
