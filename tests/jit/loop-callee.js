// A loop that calls one function in two branches looks it up once, in front of the loop. When the code is left inside the second call,
// the interpreter goes on in that function, with its own variables.
function make(k) {
    var n = k;
    return function (v) { return v.x + n; };
}

function run(o, a) {
    var s = 0;
    for (var i = 0; i < a.length; i++) {
        if (i & 1)
            s += o.f(a[i]);
        else
            s -= o.f(a[i]);
    }
    return s;
}

var os = [{ f: make(1) }, { f: make(2) }, { f: make(3) }], a = [], i, r = 0;
for (i = 0; i < 20; i++)
    a.push({ x: i });
for (i = 0; i < 20000; i++)
    r += run(os[i % 3], a);
if (r !== 200000)
    throw Error("before: " + r);
for (i = 0; i < 20; i++) {
    var b = a.slice(), want = 10 + (i & 1 ? 100 - i : i - 100);
    b[i] = { y: 0, x: 100 };
    r = run(os[i % 3], b);
    if (r !== want)
        throw Error("at " + i + ": " + r + ", not " + want);
}
