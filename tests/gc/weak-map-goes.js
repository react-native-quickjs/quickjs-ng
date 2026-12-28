// The value of an entry of a weak map belongs to its key. Keys and values are garbage and wait to be freed, a piece at a time, when the maps go: each gives up
// a value that is dead already. gc-run tests/gc/weak-map-goes.js x 0, with QJS_GC_PIECES=1 QJS_GC_THREAD=1 QJS_GC_READ_MB=0. That a map
// goes at the right time is chance: run it some twenty times.
const { reader } = dom, CARRY = 14;
const spin = n => { let s = 0; for (let i = 0; i < n; i++) s = (s + i) | 0; return s; };
const grow = [];
const more = () => { const a = []; for (let i = 0; i < 300; i++) a.push({ i }); if (grow.length < 400) grow.push(a); };
let maps = [], gone = 0;
function make(n) {
    for (let i = 0; i < n; i++) {
        const m = new WeakMap(), k = { i }, v = i & 1 ? { k, list: [k] } : new Map([[k, k]]);      // a plain value, and one with a finalizer
        k.self = k; m.set(k, v); maps.push(m);
    }
}
for (let round = 0; round < 6; round++) {
    make(40000);
    for (let k = 0; k < 3000; k++) {
        // the reader is about to say what is dead: the maps go, and the next reconcile frees them
        if (reader(6, null, 0) >= CARRY - 1 && maps.length > 0) { gone++; maps = []; for (let j = 0; j < 40; j++) more(); }
        more(); spin(2000);
        if (maps.length === 0 && reader(6, null, 0) < CARRY - 1) break;
    }
    maps = [];
}
print(reader(6, null, 0) < 0 || gone > 0 ? 'ok ' + gone : 'the maps never went in time');
