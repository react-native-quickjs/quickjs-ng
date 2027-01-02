// Compiled map and filter make their result in the storage that its elements fit: ints, doubles or values. Whatever the function returns, throws or does
// to the array, the result is that of a plain loop.
function plain(a) { const r = a.slice(); r[0] = "x"; r[0] = a[0]; return r; }
function check(got, want, what) {
    if (!Array.isArray(got) || got.length !== want.length) throw Error(what + ": length " + got.length + ", not " + want.length);
    for (let i = 0; i < want.length; i++)
        if (!Object.is(got[i], want[i]) || (i in got) !== (i in want)) throw Error(`${what}: [${i}] is ${String(got[i])}, not ${String(want[i])}`);
}
const N = 200;
const ints = Array.from({ length: N }, (_, i) => i * 7 - 300), dbls = Array.from({ length: N }, (_, i) => i ? i * 0.25 - 3.5 : -0);
const odd = ints.slice(); odd[3] = 2 ** 31 - 1;
const maps = {
    same: a => a.map(x => x), twice: a => a.map(x => x * 2), half: a => a.map(x => x / 2), or: a => a.map(x => x | 0), index: a => a.map((x, i) => i),
    more: a => a.map(x => x + 1), text: a => a.map(x => "t" + x), bool: a => a.map(x => x > 5), undef: a => a.map(x => { }), object: a => a.map(x => ({ x })).map(o => o.x),
    zero: a => a.map(x => x * 0), nan: a => a.map(x => NaN), some: a => a.map(x => x > 900 ? null : x), root: a => a.map(x => Math.sqrt(x)),
    far: a => a.map(x => x > 1e6 ? "far" : x), chain: a => a.map(x => x * 3).map(x => x - 1).filter(x => x & 1).map(x => x * 0.5),
    all: a => a.filter(x => true), none: a => a.filter(x => false), pos: a => a.filter(x => x > 0), nth: a => a.filter((x, i) => i % 3 === 0),
};
const want = new Map();
for (const a of [ints, dbls, odd]) for (const k in maps) { if (!want.has(a)) want.set(a, {}); want.get(a)[k] = maps[k](plain(a)); }
for (const only of [[ints], [dbls], [odd], [ints, dbls, plain(ints)]])
    for (const k in maps) {
        // a function of its own for each, so that each place learns from the beginning
        const f = (0, eval)("(" + maps[k] + ")");
        for (let i = 0; i < 400; i++) {
            const a = only[i % only.length], r = f(a);
            if (i % 40 < 2) {
                check(r, want.get(a)?.[k] ?? maps[k](plain(a)), k);
                if (r.length > 1) { r[1] = "s"; r.push(1.5); if (r[1] !== "s" || r.at(-1) !== 1.5) throw Error(k + ": stores"); }
            }
        }
    }

// the function throws in the middle
function stop(a, at) { return a.map((x, i) => { if (i === at) throw x; return x + 0.5; }); }
for (let i = 0; i < 2000; i++) {
    let got;
    try { got = stop(dbls, i % 50 === 49 ? 120 : -1); } catch (e) { got = e; }
    if (i % 50 === 49 ? got !== dbls[120] : got[120] !== dbls[120] + 0.5) throw Error("throw " + i);
}
// it makes the array shorter, longer, one of values, or puts a hole into it
function change(a, how) { return a.map((x, i) => { if (i === 50 && how !== 0) how(a); return x * 2; }); }
function keep(a, how) { return a.filter((x, i) => { if (i === 50 && how !== 0) how(a); return x !== 1; }); }
const hows = [a => { a.length = 100; }, a => { a.push(1, 2, 3); }, a => { a[60] = "s"; }, a => { delete a[70]; }, a => { a[55] = 0.5; }];
for (const f of [change, keep])
    for (let i = 0; i < 2000; i++) {
        const how = i % 100 === 99 ? hows[(i / 100 | 0) % hows.length] : 0;
        if (how === 0) { f(ints, 0); continue; }
        check(f(ints.slice(), how), f(plain(ints), how), "changed " + how);
    }
// another species has its say
class Mine extends Array { }
function species(a) { return a.map(x => x + 1); }
for (let i = 0; i < 1000; i++) species(ints);
const mine = Mine.from(ints);
if (!(species(mine) instanceof Mine) || species(mine)[5] !== ints[5] + 1 || species(ints) instanceof Mine) throw Error("species");
