// Garbage in cycles all the time beside a small heap that lives: it has to fit into the limit that the host has set, also when the garbage is looked
// for in pieces or by a thread. Run it with qjs --memory-limit 65536 (KB) and QJS_GC_PIECES=1000 QJS_GC_THREAD=50, QJS_GC_PIECES=1000 QJS_GC_LOCAL=1, and without.
const ring = new Array(20000);
for (let i = 0; i < 6e6; i++) { const a = { v: i, s: [i] }, b = { a }; a.b = b; ring[i % 20000] = a; }
print("ok");
