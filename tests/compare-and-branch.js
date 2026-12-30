/* A comparison and the branch behind it run as one instruction, with a constant operand in it, and a condition of several parts goes
   straight to where it leads. Every form answers what the comparison alone answers, and the operands are converted once and in order. */
function check(got, want, what) {
    if (!Object.is(got, want))
        throw Error(what + ": " + String(got) + ", expected " + String(want));
}

const str = "ab".repeat(1), rope = "x".repeat(40) + String(Math.max(1, 2));
const obj = {}, sym = Symbol("s");
const values = [0, -0, 1, -1, 2, 5, 127, 128, -128, -129, 300, 70000, 1.5, -1.5, NaN, Infinity, -Infinity, 2 ** 31, 2 ** 53, undefined, null,
    true, false, "", "0", "1", "ab", str, rope, "300", obj, [], [1], () => 1, 0n, 1n, 300n, 2n ** 70n, sym, { valueOf() { return 1; } }];
const ops = ["<", "<=", ">", ">=", "==", "!=", "===", "!=="];
const consts = ["0", "1", "-1", "5", "127", "128", "-128", "-129", "300", "70000", "null", "undefined", "'ab'", "'1'", "true", "''", "1.5", "1n"];

/* the plain answer comes from a comparison whose operands are both unknown and whose result is stored */
const plain = {};
for (const op of ops)
    plain[op] = new Function("a", "b", "const r = a " + op + " b; return r;");

function outcome(f, ...a) {
    try {
        return f(...a);
    } catch (e) {
        return e.constructor.name;
    }
}

for (const op of ops) {
    const forms = [];
    for (const c of consts) {
        const k = (0, eval)(c), e = `a ${op} ${c}`, n = `!(${e})`;
        forms.push([k, new Function("a", `if (${e}) return true; return false;`), 0]);
        forms.push([k, new Function("a", `if (${n}) return true; return false;`), 1]);
        forms.push([k, new Function("a", `return ${e};`), 0]);
        forms.push([k, new Function("a", `return (${e}) ? true : false;`), 0]);
        forms.push([k, new Function("a", `if (${e} || ${e}) return true; return false;`), 0]);
        forms.push([k, new Function("a", `if (${n} && ${n}) return true; return false;`), 1]);
        forms.push([k, new Function("a", `if ((${e} || ${e}) && (${e} || ${n})) return true; return false;`), 0]);
        forms.push([k, new Function("a", `if (!(${e} || ${e}) || ${n}) return true; return false;`), 1]);
        forms.push([k, new Function("a", `let r = ${e} || ${e}; return r;`), 0]);
        forms.push([k, new Function("a", `return ${e} || ${e} || ${e};`), 0]);
        forms.push([k, new Function("a", `return ${n} && ${n};`), 1]);
        forms.push([k, new Function("a", `return [(${e} || ${e}) && ${e}, 2][0];`), 0]);
        forms.push([k, new Function("a", `let i = 0; while (${e}) { if (i++) return true; } return false;`), 0]);
        forms.push([k, new Function("a", `let i = 0; do { if (i++) return true; } while (${e} && ${e}); return false;`), 0]);
    }
    for (const a of values) {
        for (const [k, f, neg] of forms) {
            const want = outcome(plain[op], a, k);
            check(outcome(f, a), typeof want === "boolean" && neg ? !want : want, String(f) + " of " + typeof a);
        }
        for (const b of values) {
            const want = outcome(plain[op], a, b);
            check(outcome(new Function("a", "b", `if (a ${op} b) return true; return false;`), a, b), want, "a " + op + " b");
        }
    }
}

/* bits as a condition */
for (const a of values) {
    for (const c of [0, 1, 2, 128, 1024, -1]) {
        const want = outcome(new Function("a", "b", "const r = a & b; return r != 0;"), a, c);
        check(outcome(new Function("a", `if (a & ${c}) return true; return false;`), a), want, "&" + c);
        check(outcome(new Function("a", `return a & ${c} ? true : false;`), a), want, "&" + c);
        check(outcome(new Function("a", `if (!(a & ${c})) return false; return true;`), a), want, "!&" + c);
    }
}

/* arithmetic with a constant on the right */
for (const op of ["+", "-", "*", "/", "%", "**", "&", "|", "^", "<<", ">>", ">>>"]) {
    const two = new Function("a", "b", `const r = a ${op} b; return r;`);
    for (const c of ["0", "1", "3", "200", "40000"]) {
        const one = new Function("a", `return a ${op} ${c};`), k = +c;
        for (const a of values) {
            const x = outcome(two, a, k), y = outcome(one, a);
            check(typeof y === "object" ? 0 : y, typeof x === "object" ? 0 : x, "a " + op + " " + c);
        }
    }
}

/* conversions: once each, in order, and an exception from the place of the comparison */
{
    let log = "";
    const a = { valueOf() { log += "a"; return 1; } }, b = { valueOf() { log += "b"; return 2; } };
    if (a < b || a > b) log += "!";
    if (a > b && a < b) log += "?";
    if (a < 5) log += "<";
    if (a & 1) log += "&";
    switch (1) { case a: log += "never"; break; default: log += "."; }
    check(log, "ab!aba<a&.", "order");
    const t = { valueOf() { throw new RangeError("conversion"); } };
    let where;
    try {
        if (0 || t > 3) where = "taken";
    } catch (e) {
        where = e.message;
    }
    check(where, "conversion", "throws");
}

/* a switch over numbers and strings, with fall-through and a default in the middle */
function sw(x) {
    let r = "";
    switch (x) {
    case 0: r += "0";
    case 1: r += "1"; break;
    case 300: r += "300"; break;
    default: r += "d";
    case "one": r += "one"; break;
    case null: r += "null"; break;
    case undefined: r += "undefined"; break;
    case NaN: r += "nan"; break;
    case 1.5: r += "1.5"; break;
    case true: r += "true";
    }
    return r;
}
check([0, -0, 1, 300, "one", "on" + "e", null, undefined, NaN, 1.5, true, false, "1", 1n].map(sw).join(),
    "01,01,1,300,one,one,null,undefined,done,1.5,true,done,done,done", "switch");

/* runs of numbers in a switch, near and far apart, met by every kind of value, and variables that are read before they are set */
{
    const near = new Function("x", "switch (x) {" + Array.from({ length: 60 }, (_, i) => `case ${i * 2}: return ${i};`).join("") + "} return -1;");
    const far = new Function("x", "switch (x) {" + Array.from({ length: 60 }, (_, i) => `case ${i * 999}: return ${i};`).join("") + "default: return -1; }");
    for (let i = -3; i < 125; i++) {
        check(near(i), i >= 0 && i < 120 && i % 2 === 0 ? i / 2 : -1, "near " + i);
        check(far(i * 999), i >= 0 && i < 60 ? i : -1, "far " + i);
        check(far(i * 999 + 1), -1, "far + 1 " + i);
    }
    for (const x of ["2", null, undefined, 2n, {}, NaN, 2.5])
        check(near(x), -1, "near " + typeof x);
    check(near(4.0) + near(-0), 2, "near, numbers");
    const early = [() => v1, () => { v1 = 2; }, () => v1 === 1 || v1 === 2];
    for (const f of early)
        check(outcome(f), "ReferenceError", "early");
    let v1 = 1;
    check(early[2]() && early[0]() === 1, true, "set");
    early[1]();
    check(v1, 2, "written");
    check(outcome(() => { { late; let late = 1; } }), "ReferenceError", "early in a block");
    check(outcome(() => { { late = 2; let late = 1; } }), "ReferenceError", "written early in a block");
}

/* the value of a condition that is kept, and values in mixed conditions */
function mixed(a, b, c) {
    const v = [a || b, a && b, a || b && c, (a || b) && c, a && b || c, (a || b) || c, !(a || b) || c, a ?? b];
    let w = 0;
    if (a || b) w |= 1;
    if (a && b) w |= 2;
    if (a || b && c) w |= 4;
    if ((a || b) && c) w |= 8;
    if (a && b || c) w |= 16;
    if (!(a && b) && (c || a)) w |= 32;
    if ((a && b) || (b && c) || (a && c)) w |= 64;
    for (let i = 0; i < 2 && (a || b); i++) w += 256;
    v.push(w, (a || b ? 1 : 2) + (a && c ? 10 : 20));
    return v;
}
for (const a of [0, 1, "", "x", null])
    for (const b of [0, 2, undefined])
        for (const c of [false, "c"]) {
            const A = !!a, B = !!b, C = !!c, v = mixed(a, b, c);
            const w = (A || B ? 1 : 0) | (A && B ? 2 : 0) | (A || B && C ? 4 : 0) | ((A || B) && C ? 8 : 0) | (A && B || C ? 16 : 0) |
                (!(A && B) && (C || A) ? 32 : 0) | (A && B || B && C || A && C ? 64 : 0);
            check(v[8], w + (A || B ? 512 : 0), "conditions");
            check(v[0], A ? a : b, "||");
            check(v[1], A ? b : a, "&&");
            check(v[3], A || B ? c : A ? a : b, "(a || b) && c");
            check(v[9], (A || B ? 1 : 2) + (A && C ? 10 : 20), "?:");
        }

/* a condition whose last part always throws */
{
    const fixed = 1;
    function f(a) { if (a || (fixed = 2)) return 1; return 2; }
    check(f(1), 1, "taken before the part that throws");
    check(outcome(f, 0), "TypeError", "the part that throws");
}

/* arguments computed in place: nested calls, values used twice, calls between arguments, conditions as arguments, generators */
function args() { return Array.prototype.join.call(arguments, " "); }
function two(x) { return x + x; }
class K { constructor(...a) { this.a = a; } }
function calls(o, x, y) {
    let z = x;
    return [args(x, two(x), y), args(two(two(x)), two(y)), args(z = y, z, z++, z), args(x ? y : x, x || y, x && y), o.m(o.m(x), o.m(y, x)),
        new K(two(x), new K(y).a[0]).a.join(), args(...[x, y], two(x)), args(args(args(x), y), args()), args((x, y), [x, y][1], { x }.x)].join("|");
}
const o = { m(p, q) { return `<${p},${q}>`; } };
check(calls(o, 3, 4), "3 6 4|12 8|4 4 4 5|4 3 4|<<3,undefined>,<4,3>>|6,4|3 4 6|3 4 |4 4 3", "calls");
function* gen(x) { return args(two(x), yield x, two(x), yield args(x, yield 1)); }
{
    const g = gen(2);
    check([g.next(), g.next("p"), g.next("q"), g.next("r")].map(r => r.value).join("|"), "2|1|2 q|4 p 4 r", "generator");
}
