/* A random program for the JIT:  node gen.mjs SEED OUT.js   (see fuzz.py)
 *
 * Statements, loops and calls over a few variables whose kinds are mostly known to the generator, so the programs compute something and do
 * not only throw. Functions and classes are small, to be built into their callers; objects are made and used at once, and now and then one
 * escapes; arrays and variables change their kind late in a loop. Everything is folded into a checksum that is printed often. */
import fs from "node:fs";
let seed = +process.argv[2] * 2654435761 >>> 0 || 1;
const rnd = () => { seed ^= seed << 13; seed >>>= 0; seed ^= seed >>> 17; seed ^= seed << 5; seed >>>= 0; return seed; };
const ri = n => rnd() % n, pick = a => a[ri(a.length)], chance = p => ri(1000) < p * 1000;
const RICH = process.argv[2] % 2 === 1;    // half of the programs also use the built-in objects and the newer syntax
let uid = 0;
const id = p => p + uid++;

const FIELDS = ["a", "b", "c", "d"];
let fns = [], classes = [], budget;

/* scope: { num, obj, arr, str, any, ta: names; ro: names not to assign; idx: loop counters } */
const child = s => ({ ...s, num: [...s.num], obj: [...s.obj], arr: [...s.arr], str: [...s.str], any: [...s.any], ro: [...s.ro], idx: [...s.idx], cls: [...s.cls] });

function lit() { return pick(["0", "1", "2", "3", "7", "-1", "-5", "0.5", "1.25", "255", "65535", "2147483647", "-2147483648", "4294967295", "1e10", "-0", "1e-3", "100"]); }

/* A number out of built-in objects and the forms of calls. What they work on is made by the prelude below. */
function rich(s, d) {
    const n = () => num(s, d + 2), at = () => pick([() => ri(9) * 8, () => s.idx.length ? `(${pick(s.idx)} & 7) * 8` : ri(60), () => `(${n()} & 63)`, () => ri(70)])();
    const order = () => pick(["true", "false", "ord", "ord", "!ord", ""]), kind = () => pick(["Int8", "Uint8", "Int16", "Uint16", "Int32", "Uint32", "Float32", "Float64"]);
    const list = () => s.arr.length && chance(.7) ? pick(s.arr) : `[${n()}, , ${n()}]`, fn = () => pick([`(x) => x + ${n()}`, `(x, i) => i & 1 ? x : ${n()}`, "inc", "dbl", `function (x) { return x > ${n()} ? 1 : 2; }`]);
    const key = () => pick(['"a"', '"b"', '"zz"', "nm", "nm", s.str.length ? pick(s.str) : "nm"]), o = () => s.obj.length ? pick(s.obj) : "bag";
    switch (ri(34)) {
    case 0: case 1: case 2: return `dv.get${kind()}(${at()}, ${order() || "0"})`;
    case 3: case 4: case 5: return `(dv.set${kind()}(${at()}, ${n()}, ${order() || "0"}), 1)`;
    case 6: return `(map.set(${pick([n(), key()])}, ${n()}).size)`;
    case 7: return `(map.get(${pick([n(), key()])}) || 0)`;
    case 8: return `(set.${pick(["add", "has", "delete"])}(${n()}) ? 3 : 4)`;
    case 9: return `sumOf(gen(${ri(12)}, ${n()}))`;
    case 10: return `rest(${n()}, ...${list()}${chance(.4) ? `, ...${list()}` : ""}${chance(.4) ? `, ${n()}` : ""})`;
    case 11: return `new ${pick(["Nt", "Nu", "Nt"])}(...${list()}).total(${n()})`;
    case 12: return `Reflect.construct(Nt, ${list()}, ${pick(["Nt", "Nu"])}).total(1)`;
    case 13: return `rest.${pick([`apply(null, ${list()})`, `call(null, ${n()}, ${n()})`, `bind(null, ${n()})(${n()})`])}`;
    case 14: case 15: return `${o()}[${key()}]`;
    case 16: return `(${o()}[${key()}] = ${n()})`;
    case 17: return `(${key()} in ${o()} ? 1 : 0)`;
    case 18: return `(${index(s, d)} in ${pick([list(), s.ta.length ? pick(s.ta) : "[1, , 2]"])} ? 1 : 0)`;
    case 19: return `Object.${pick(["keys", "values", "entries"])}(${o()}).length`;
    case 20: return `${list()}.map(${fn()}).length`;
    case 21: return `(${list()}.reduce((a, x) => a + (x | 0), ${n()}))`;
    case 22: return `twiceBy(${fn()}, ${n()})`;
    case 23: return `(${list()}.filter(${fn()}).length + ${list()}.some((x) => x > ${n()}))`;
    case 24: return `${list()}.${pick(["indexOf", "lastIndexOf", "includes"])}(${n()})`.replace(/^(.*includes.*)$/, "+$1");
    case 25: return `(text.match(${pick(["/a+/g", "/(b)|(c)/", "/[x-z]/"])}) || []).length`;
    case 26: return `(text = text.replace(${pick(["/a/g", "/b(.)/", '"c"'])}, ${pick(['"$&a"', '"b"', `() => "${pick(["x", "ac", ""])}"`])}).slice(0, 40) + "abc").length`;
    case 27: return `text.split(${pick(['""', '"a"', "/b/"])}).length`;
    case 28: return `text.${pick(["charCodeAt", "codePointAt", "indexOf"])}(${pick([n(), '"b"'])})`;
    case 29: return "`${" + n() + "} and ${" + key() + "}`.length";
    case 30: return `(${o()}?.${pick(FIELDS)} ?? ${n()})`;
    case 31: return `Number(BigInt(${n()} | 0) ${pick(["+", "*", "-", "&"])} ${pick(["3n", "-7n", "big"])})`;
    case 32: return `args(${n()}, ${n()})`;
    default: return `Math.${pick(["min", "max"])}(${n()}, ${n()}, ${n()})`;
    }
}
function num(s, d = 0) {
    if (RICH && d < 4 && chance(.13)) return rich(s, d);
    const lv = d > 3 ? ri(4) : ri(30);
    switch (lv) {
    case 0: case 1: case 2: return pick([...s.num, ...s.idx, lit()]);
    case 3: return pick([...s.idx, lit()]);
    case 4: case 5: case 6: case 7: return `(${num(s, d + 1)} ${pick(["+", "-", "*", "+", "-"])} ${num(s, d + 1)})`;
    case 8: return `(${num(s, d + 1)} ${pick(["/", "%"])} ${num(s, d + 1)})`;
    case 9: case 10: return `(${num(s, d + 1)} ${pick(["|", "&", "^", "<<", ">>", ">>>"])} ${num(s, d + 1)})`;
    case 11: return `(${num(s, d + 1)} | 0)`;
    case 12: return `Math.${pick(["floor", "abs", "sqrt", "ceil", "round", "trunc", "imul", "min", "max", "fround", "sign", "clz32"])}(${num(s, d + 1)}, ${num(s, d + 1)})`;
    case 13: case 14: case 15: if (s.obj.length) return `${pick(s.obj)}.${pick(FIELDS)}`; return num(s, d + 1);
    case 16: case 17: if (s.arr.length) return `${pick(s.arr)}[${index(s, d)}]`; return num(s, d + 1);
    case 18: if (s.arr.length) return `${pick(s.arr)}.length`; return lit();
    case 19: if (s.ta.length) return `${pick(s.ta)}[${index(s, d)}]`; return lit();
    case 20: case 21: case 22: if (fns.length) { const f = pick(fns); return `${f.name}(${f.args.map(k => arg(s, k, d + 1)).join(", ")})`; } return num(s, d + 1);
    case 23: if (s.cls.length) return `${pick(s.cls)}.${pick(["get", "sum", "twice"])}(${num(s, d + 1)})`; return num(s, d + 1);
    case 24: if (s.str.length) return `${pick(s.str)}.${pick(["length", "charCodeAt(" + num(s, d + 1) + ")", "indexOf('a')"])}`; return lit();
    case 25: return `(${cond(s, d + 1)} ? ${num(s, d + 1)} : ${num(s, d + 1)})`;
    case 26: return `${pick(["-", "+", "~"])}(${num(s, d + 1)})`;
    case 27: { const o = objlit(s, d + 1); return `(${o}).${pick(FIELDS)}`; }
    case 28: if (s.obj.length) { const o = pick(s.obj); return `(${o} && ${o}.${pick(FIELDS)} || ${num(s, d + 1)})`; } return lit();
    default: return `+(${cond(s, d + 1)})`;
    }
}
function index(s, d) { return pick([() => s.idx.length ? `${pick(s.idx)} & 7` : ri(8), () => ri(9), () => s.idx.length ? pick(s.idx) : ri(4), () => `(${num(s, d + 2)}) & 15`])(); }
function cond(s, d = 0) {
    switch (d > 3 ? ri(2) : ri(8)) {
    case 0: case 1: case 2: return `${num(s, d + 1)} ${pick(["<", ">", "<=", ">=", "==", "!=", "===", "!=="])} ${num(s, d + 1)}`;
    case 3: return `(${cond(s, d + 1)} ${pick(["&&", "||"])} ${cond(s, d + 1)})`;
    case 4: return `!(${cond(s, d + 1)})`;
    case 5: if (s.any.length) return `${pick(s.any)} ${pick(["== null", "=== undefined", "!== null"])}`; return cond(s, d + 1);
    case 6: if (s.any.length) return `typeof ${pick(s.any)} ${pick(["===", "!=="])} ${pick(["'number'", "'object'", "'string'", "'undefined'"])}`; return cond(s, d + 1);
    default: if (s.any.length && classes.length) return `${pick([...s.any, ...s.cls])} instanceof ${pick(classes)}`; return cond(s, d + 1);
    }
}
function objlit(s, d) {
    const n = pick([4, 4, 4, 3]), f = n === 4 && chance(.85) ? FIELDS : [...FIELDS].sort(() => chance(.5) ? 1 : -1);
    return `{ ${f.map(k => `${k}: ${chance(.1) ? any(s, d + 1) : num(s, d + 1)}`).join(", ")} }`;
}
function str(s, d) { return pick([() => `"${pick(["", "a", "ab", "xyz", "\\u1234"])}"`, () => s.str.length ? pick(s.str) : '"q"', () => `(${num(s, d + 2)} + "")`, () => `(${str(s, d + 1)} + ${num(s, d + 2)})`, () => s.str.length ? `${pick(s.str)}.slice(-3)` : '"w"'])(); }
function any(s, d) { return pick([() => num(s, d + 1), () => str(s, d + 1), () => "null", () => "undefined", () => s.obj.length ? pick(s.obj) : "0", () => `${cond(s, d + 1)}`, () => s.any.length ? pick(s.any) : "1"])(); }
function arg(s, k, d) {
    switch (k) {
    case "obj": return s.obj.length && chance(.6) ? pick(s.obj) : objlit(s, d);
    case "arr": return s.arr.length && chance(.8) ? pick(s.arr) : `[${num(s, d)}, ${num(s, d)}]`;
    default: return num(s, d);
    }
}

function block(s, n, loop) {
    const c = child(s), out = [];
    for (let i = 0; i < n; i++) out.push(stmt(c, loop));
    return `{\n${out.join("\n")}\n}`;
}
function assignable(s) { return s.num.filter(x => !s.ro.includes(x)); }
function stmt(s, loop) {
    if (budget-- < 0) return `h = mix(h, ${num(s, 2)});`;
    const vs = assignable(s), v = vs.length ? pick(vs) : null;
    switch (ri(32)) {
    case 0: case 1: { const n = id("n"), t = `let ${n} = ${num(s)};`; s.num.push(n); return t; }
    case 2: case 3: { const n = id("o"), t = `const ${n} = ${objlit(s, 1)};`; s.obj.push(n); return t; }
    case 4: { const n = id("r"), t = `const ${n} = [${Array.from({ length: ri(6) }, () => chance(.05) ? "" : num(s, 2)).join(", ")}];`; s.arr.push(n); return t; }
    case 5: { const n = id("s"), t = `let ${n} = ${str(s, 1)};`; s.str.push(n); return t; }
    case 6: { const n = id("x"), t = `let ${n} = ${any(s, 1)};`; s.any.push(n); return t; }
    case 7: if (classes.length) { const n = id("k"), t = `const ${n} = new ${pick(classes)}(${num(s, 1)}, ${num(s, 1)});`; s.cls.push(n); return t; } return stmt(s, loop);
    case 8: case 9: case 10: if (v) return `${v} ${pick(["=", "+=", "-=", "*=", "|=", "&=", "=", ">>="])} ${num(s)};`; return stmt(s, loop);
    case 11: if (v) return `${v}${pick(["++", "--"])};`; return stmt(s, loop);
    case 12: case 13: if (s.obj.length) return `${pick(s.obj)}.${pick(FIELDS)} ${pick(["=", "+=", "=", "|="])} ${num(s)};`; return stmt(s, loop);
    case 14: case 15: if (s.arr.length) return `${pick(s.arr)}[${index(s, 1)}] = ${num(s, 1)};`; return stmt(s, loop);
    case 16: if (s.arr.length) return pick([a => `if (${a}.length < 40) ${a}.push(${num(s, 1)});`, a => `h = mix(h, ${a}.pop());`, a => `${a}.length = ${ri(5)};`, a => `h = mix(h, ${a}.join());`])(pick(s.arr)); return stmt(s, loop);
    case 17: if (s.ta.length) return `${pick(s.ta)}[${index(s, 1)}] = ${num(s, 1)};`; return stmt(s, loop);
    case 18: case 19: case 20: { const a = block(s, 1 + ri(3), loop); return `if (${cond(s)}) ${a}${chance(.5) ? ` else ${block(s, 1 + ri(2), loop)}` : ""}`; }
    case 21: case 22: if (loop < 3) { const i = id("i"), c = child(s); c.idx.push(i); c.inl = 1; let lab = ""; if (chance(.2)) { c.lab = id("L"); lab = c.lab + ": "; } const up = chance(.8), n = [60, 12, 5][loop];
        return `${lab}for (let ${i} = ${up ? 0 : n}; ${i} ${up ? `< ${n}` : "> 0"}; ${i}${up ? pick(["++", "++", " += 2"]) : "--"}) ${block(c, 2 + ri(4), loop + 1)}`; } return stmt(s, loop);
    case 23: if (loop < 3 && s.arr.length) { const n = id("e"), c = child(s); c.any.push(n); c.inl = 1; return `for (const ${n} of ${pick(s.arr)}) ${block(c, 1 + ri(3), loop + 1)}`; } return stmt(s, loop);
    case 24: if (loop < 3 && s.obj.length) { const n = id("p"), c = child(s); c.str.push(n); c.inl = 1; return `for (const ${n} in ${pick(s.obj)}) ${block(c, 1 + ri(2), loop + 1)}`; } return stmt(s, loop);
    case 25: if (s.inl && chance(.85)) return `if (${cond(s, 2)}) ${pick(["break", "continue", "break", "continue", s.lab ? "break " + s.lab : "break", s.lab ? "continue " + s.lab : "continue"])};`; return `if (${cond(s, 2)}) return ${num(s, 2)};`;
    case 26: { const fin = chance(.4); return `try ${block(s, 1 + ri(3), loop)}${!fin || chance(.5) ? ` catch (e) ${chance(.5) ? "{ h = mix(h, e.name); }" : block(s, 1 + ri(2), loop)}` : ""}${fin ? ` finally ${block(s, 1 + ri(2), loop)}` : ""}`; }
    case 27: { const f = id("f"), n = v; return `const ${f} = (q) => { ${n ? `${n} = ${num(s, 2)};` : ""} return q + ${num(s, 2)}; }; h = mix(h, ${f}(${num(s, 2)}));`; }
    case 28: if (s.obj.length) { const a = id("n"), b = id("n"), o = pick(s.obj); s.num.push(a, b); return `let { a: ${a}, ${pick(["b", "c", "zz"])}: ${b} = ${num(s, 3)} } = ${o};`; } return stmt(s, loop);
    case 29: if (loop && s.idx.length) { const i = pick(s.idx); return `if (${i} === ${4 + ri(50)}) { ${pick([() => s.obj.length ? `escape(${pick(s.obj)});` : "", () => s.obj.length ? `${pick(s.obj)}.${pick(FIELDS)} = ${pick(['"s"', "null", "1.5", "{}", "undefined"])};` : "",
            () => s.obj.length ? `delete ${pick(s.obj)}.${pick(FIELDS)};` : "", () => s.arr.length ? `${pick(s.arr)}[${ri(6)}] = ${pick(['"t"', "null", "1.5"])};` : "", () => s.arr.length ? `escape(${pick(s.arr)});` : "", () => "throw new RangeError();"])()} }`; } return stmt(s, loop);
    case 30: if (v) return `switch (${num(s, 2)} & 3) { case 0: ${v} = ${num(s, 2)}; break; case 1: ${v}++; ${chance(.5) ? "break;" : ""} case 2: h = mix(h, ${v}); break; default: ${v} = ${num(s, 3)}; }`; return stmt(s, loop);
    default: return `h = mix(h, ${pick([() => num(s, 1), () => any(s, 1), () => s.str.length ? pick(s.str) : num(s, 1), () => s.any.length ? pick(s.any) : num(s, 1)])()});`;
    }
}
const empty = () => ({ num: [], obj: [], arr: [], str: [], any: [], ro: [], idx: [], ta: [], cls: [] });

let src = `${chance(.5) ? '"use strict";\n' : ""}var h = 0, kept = [];
function mix(h, v) { if (typeof v === "number") { if (v !== (v | 0)) v = v !== v ? 77 : Math.floor(v * 64) % 1000003 | 0; } else { const t = String(v); v = t.length * 31 + (t.charCodeAt(t.length >> 1) | 0); } return (h * 31 + v) | 0; }
function escape(o) { kept.push(o); if (kept.length > 9) kept.shift(); if (kept[0] && typeof kept[0] === "object" && kept[0].a !== undefined) kept[0].b = kept.length; }
`;
if (RICH)
    src += `var dv = new DataView(new ArrayBuffer(72)), ord = false, map = new Map, set = new Set, nm = "a", text = "abcabc", big = 12345678901234567890n, bag = { a: 1 };
function* gen(n, v) { for (let i = 0; i < n; i++) { const got = yield v + i; if (got) v += got; } return v; }
function sumOf(it) { let s = 0; for (const x of it) { s += x; if (s > 1e6) break; } return s; }
function rest(first, ...more) { let s = +first; for (let i = 0; i < more.length; i++) s += more[i] | 0; return s + more.length; }
class Nt { constructor(...a) { this.own = new.target === Nt ? 1 : 2; this.n = a.length; this.first = a[0]; } total(x) { return this.own * 100 + this.n + x + (this.first | 0); } }
class Nu extends Nt { constructor(...a) { super(...a, 5); this.u = 1; } }
function inc(x) { return x + 1; } function dbl(x) { return x * 2; }
function twiceBy(f, x) { return +f(f(x, 0), 1); }
function args(a, b) { arguments[0] = b; return arguments.length + a + (arguments[1] | 0); }
`;
const nf = 1 + ri(5), nc = ri(3);
for (let i = 0; i < nc; i++) {
    const n = id("K"), base = i && chance(.6) ? classes[i - 1] : null, s = empty();
    s.num.push("u", "v");
    src += `class ${n}${base ? ` extends ${base}` : ""} { ${chance(.3) ? `z = ${lit()}; ` : ""}${chance(.3) ? "#p = 1; " : ""}
constructor(u, v) { ${base ? `super(${num(s, 3)}, v);` : "this.u = u; this.v = v;"} this.w${i} = ${num(s, 3)}; }
get(i) { return this.${pick(["u", "v", `w${i}`])}; } sum(i) { this.u += i; return this.u + ${base && chance(.6) ? "super.sum(1)" : "this.v"}; } ${base ? "" : `twice(i) { return this.get(i) * 2; } `}get val() { return this.v; } }\n`;
    classes.push(n);
}
for (let i = 0; i < nf; i++) {
    const name = id("g"), args = Array.from({ length: 1 + ri(3) }, () => pick(["num", "num", "obj", "arr"])), names = args.map(() => id("p")), s = empty();
    args.forEach((k, j) => s[k].push(names[j]));
    budget = 6;
    const body = Array.from({ length: ri(4) }, () => stmt(s, 2)).join("\n");
    src += `function ${name}(${names.join(", ")}) {\n${body}\nreturn ${num(s, 1)};\n}\n`;
    fns.push({ name, args });
}
for (let i = 0; i < 3; i++) {
    const s = empty(), m = id("main"), ta = id("t"), c = id("c");
    s.ta.push(ta); s.idx.push(c); s.num.push("m0", "m1"); s.arr.push("ar"); s.obj.push("ob");
    budget = 30;
    src += `function ${m}(${c}, ar, ob) {\nlet m0 = ${lit()}, m1 = ${c}; const ${ta} = new ${pick(["Int32Array", "Float64Array", "Uint8Array", "Uint32Array", "Int8Array", "Uint8ClampedArray", "Float32Array", "Int16Array"])}(8);\n`
        + Array.from({ length: 4 + ri(6) }, () => stmt(s, 0)).join("\n") + `\nreturn m0 + m1;\n}
{ const ar = [1, 2, 3, 4], ob = { a: 1, b: 2, c: 3, d: 4 };
for (let i = 0; i < 24; i++) { ${RICH ? 'ord = i % 8 > 3; if (i === 13) nm = "b";' : ""} try { h = mix(h, ${m}(i, ${chance(.5) ? "ar" : "[i, 2, 3]"}, ${chance(.5) ? "ob" : "{ a: i, b: 1, c: 2, d: 3 }"})); } catch (e) { h = mix(h, e.name); } if (i % 4 === 3) { print(i, h); if (ar.length > 60) ar.length = 3; } } }\n`;
}
fs.writeFileSync(process.argv[3], src);
