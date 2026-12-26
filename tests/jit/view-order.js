// DataView with a byte order that is known only when it runs, lengths of views and buffers also after they are gone, true and false compared loosely, `in` on typed arrays
const b = new ArrayBuffer(24), v = new DataView(b), w = new DataView(b, 4, 12), out = [];
const T = [["Int8", -5], ["Uint8", 250], ["Int16", -300], ["Uint16", 65000], ["Int32", -70000], ["Uint32", 4000000000], ["Float32", 1.5], ["Float64", -2.25]];
const F = T.map(([n]) => [new Function("v", "i", "x", "o", `v.set${n}(i, x, o); return v.get${n}(i, o);`), new Function("v", "i", "o", `return v.get${n}(i, o);`)]);
function lens(v, b) { let r = ""; try { r += v.byteLength; } catch (e) { r += e.name; } try { r += "/" + b.byteLength; } catch (e) { r += e.name; } return r; }
function eq(a, b) { return a == b; } function ne(a, b) { return a != b; } function has(k, a) { return k in a; }
function note(s) { if (s !== out[out.length - 1]) out.push(s); }
for (const orders of [[true], [true, false], [true, false, undefined, 1, 0, "", "x", null, {}]])
    for (let k = 0; k < 500; k++) note(orders.map((o) => T.map(([, x], i) => [F[i][0](k & 1 ? v : w, 4, x, o), F[i][1](v, 8, o), F[i][1](v, 4, !o)].join()).join(";")).join("|") + new Uint8Array(b).join());
for (let k = 0; k < 500; k++) note(lens(v, b) + lens(w, b) + lens(new DataView(b, 24), b));
const B = [true, false];
for (let k = 0; k < 500; k++) note(B.map((x) => B.map((y) => [eq(x, y), ne(x, y)].join()).join()).join(";"));
for (let k = 0; k < 500; k++) note([[true, 1], [false, 0], [true, "1"], [false, null], [false, undefined], [null, undefined], [true, 2], [false, ""], [{}, true], [NaN, false]].map(([x, y]) => [eq(x, y), ne(x, y), eq(y, x)].join()).join(";"));
const ta = new Uint8Array(4); Uint8Array.prototype[7] = 1;
for (let k = 0; k < 500; k++) note([0, 3, 4, 7, -1, 1.5, "2", "-0", "x", "length"].map((i) => has(i, ta)).join());
delete Uint8Array.prototype[7];
structuredCloneOr(b); for (let k = 0; k < 50; k++) note(lens(v, b) + lens(w, b) + has(0, new Uint8Array(0)));
for (let k = 0; k < 50; k++) { let r; try { r = F[2][1](v, 4, k & 1); } catch (e) { r = e.name; } note("" + r); }
function structuredCloneOr(b) { if (b.transfer) b.transfer(); }
(typeof print === "function" ? print : console.log)(out.join("\n"));
