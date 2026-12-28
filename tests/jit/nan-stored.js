// The bytes of a NaN in a typed array or a DataView are the same whoever writes them: no sign, one form.
var log = typeof console !== "undefined" ? console.log : print;
function hex(b) { return Array.from(new Uint8Array(b)).reverse().map((x) => x.toString(16).padStart(2, "0")).join(""); }
var zero = 0, f = new Float64Array(1), g = new Float32Array(1), d = new DataView(new ArrayBuffer(8)), e = new DataView(new ArrayBuffer(4));
function store(x) { f[0] = x; g[0] = x; d.setFloat64(0, x, true); e.setFloat32(0, x, true); }
function big(x) { d.setFloat64(0, x); e.setFloat32(0, x); }
function literal() { f[0] = NaN; g[0] = NaN; d.setFloat64(0, NaN, true); }
function show(w) { log(w, hex(f.buffer), hex(g.buffer), hex(d.buffer), hex(e.buffer)); }
var a = new Float64Array(67), b = new Float64Array(67), c = new Float64Array(67), s = new Float32Array(67);
for (var i = 0; i < 67; i++) { a[i] = i % 3 ? -i : 0; b[i] = i % 3; }
function divide() { for (var i = 0; i < 67; i++) c[i] = a[i] / b[i]; }
function narrow() { for (var i = 0; i < 67; i++) s[i] = a[i] / b[i]; }
for (var round = 0; round < 3; round++) {
    store(zero / zero); show("divided"); store(NaN); show("NaN"); store(-(zero / zero)); show("negated"); store(-0); show("-0"); store(-Infinity); show("-Infinity");
    big(zero / zero); show("other order"); literal(); show("literal");
    divide(); narrow(); log(hex(c.buffer)); log(hex(s.buffer));
    for (var i = 0; i < 20000; i++) { store(i % 7 ? i * -0.5 : zero / zero); big(i % 5 ? i * -0.5 : zero / zero); literal(); if (i % 20 === 0) { divide(); narrow(); } }
}
