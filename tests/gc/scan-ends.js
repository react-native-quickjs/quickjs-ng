// A search for garbage in pieces ends also when the program takes dead objects through weak references all the time, each of which is live again then:
// a large dead cycle has to be freed long before all of them were taken. Run it with qjs --std and QJS_GC_PIECES=300 QJS_GC_LOCAL=0; without pieces a full
// collection may not be due before it ends.
const N = 300000, refs = [], wait = new Array(50000), say = globalThis.print ?? console.log;
let freed = false, at = 0, n = 0, taken = 0, keep = [];
const registry = new FinalizationRegistry(() => { freed = true; });
for (let i = 0; i < N; i++) { const o = { i, me: null }; o.me = o; keep.push(o); refs.push(new WeakRef(o)); }
(() => {
    const ring = [];
    for (let i = 0; i < 100000; i++) ring.push({ i, ring });
    registry.register(ring, 0);
    keep.push(ring);
})();
const timer = globalThis.os?.setTimeout ?? setTimeout;
function round() {
    for (let k = 0; k < 500 && at < N; k++) {
        const o = refs[at++].deref();
        if (o !== undefined) { taken++; if (o.me !== o) throw Error("a dead object was found"); }
        for (let j = 0; j < 60; j++) { const c = { j, me: null }; c.me = c; wait[n++ % 50000] = c; }      // so that the heap grows and a search is due
    }
    if (freed) say("ok");
    else if (at === N) throw Error("the dead cycle was not freed");
    else timer(round, 0);
}
// all of it is old and no search is under way when it is dropped
timer(() => { globalThis.std?.gc(); keep = null; round(); }, 0);
