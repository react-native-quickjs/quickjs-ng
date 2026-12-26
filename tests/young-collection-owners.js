// cycles that die young: some hold the last reference to an old object, which holds the last one to a young object that is no garbage itself
var keep = [], olds = [], i, j, r;
function make(n) { return { n: n, list: [n, n + 1, "s" + n], in: { n: n } }; }
for (i = 0; i < 20000; i++) { olds.push({ id: i, held: null, text: "old" + i }); keep.push(make(i)); }
for (r = 0; r < 60; r++) {
    for (i = 0; i < 20000; i++) {
        var a = { r: r, i: i, pad: [i, i + 1, i + 2, i + 3] }, b = { a: a, arr: [a, "t" + i] };
        a.b = b;                                        /* a cycle, garbage at the end of the turn */
        b.live = keep[(i * 7) % keep.length];           /* refers to one that lives */
        if (i % 40 === 0) {
            j = (r * 500 + i / 40) % olds.length;
            var o = olds[j];
            if (o !== null) {
                olds[j] = null;
                o.held = make(i); o.held.up = keep[i % keep.length].in;
                b.o = o;                                /* the cycle is the only owner of an old one now */
                if (i % 80 === 0) keep.push(o.held);    /* and half of what that holds lives on elsewhere */
                o = null;
            }
        }
        if (i % 16 === 0) keep[(i + r) % 20000] = make(i);
        a = b = null;
    }
}
var sum = 0, bad = 0;
for (i = 0; i < keep.length; i++) {
    var k = keep[i];
    if (k.list[0] !== k.n || k.list[1] !== k.n + 1 || k.list[2] !== "s" + k.n || k.in.n !== k.n || (k.up && typeof k.up.n !== "number")) bad++;
    sum += k.n;
}
if (bad) throw Error(bad + " damaged");
print("young-collection-owners ok", keep.length, sum);
