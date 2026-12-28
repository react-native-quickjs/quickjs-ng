// A program that fills its memory limit with what lives, drops that, and then makes garbage in cycles beside a small heap, and a large array now and then:
// what was in use once must not keep the collection from coming in time. Run it with qjs --memory-limit 65536 (KB) and QJS_GC_PIECES=1000 QJS_GC_THREAD=50,
// QJS_GC_PIECES=1000 QJS_GC_LOCAL=1. The collection in one stop does not promise it: it needs up to 80 MB here.
let big = [];
for (let i = 0; i < 6800; i++) big.push(new Array(1000).fill(i + 0.5));
for (let i = 0; i < 3e5; i++) { const a = { i }; a.a = a; }
big = null;
const ring = new Array(2000);
for (let i = 0; i < 2e6; i++) {
    const a = { v: i, s: [i] }, b = { a };
    a.b = b;
    ring[i % 2000] = a;
    if (i % 50000 === 0 && new Array(800000).fill(0.5).length !== 800000) throw Error("length");
}
print("ok");
