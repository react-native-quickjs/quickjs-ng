#!/usr/bin/env python3
"""Changes existing test programs at random and runs them without the JIT and in several of its modes. A difference or a crash is a bug.

    mutate.py SHELL V8 [--dir DIR] [--first SEED] [--count N] [--seconds S] [--jobs N] [--asan SHELL] [--only SEED] [--no-reduce] [--young] [--node]

SHELL is tests/v8/shell.c linked with an engine built with QJS_JIT_DEBUG, V8 a checkout that has test/mjsunit (data here: nothing is run from inside it).
The programs are those of mjsunit and of this directory. What an assertion of mjsunit gets is printed and never stops the program, so that each one is a
place where the modes are compared. DIR gets SEED.js, SEED.min.js (cut down) and SEED.txt for what failed. The same seed always gives the same program.
--young: programs that are put together from CALLBACKS below, in which objects are made and collected while the engine is in the middle of something.
--node: those are run by node as well. Programs made of files of V8 are not."""
import argparse, glob, os, random, re, resource, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))

PRELUDE = r"""
{
    const print0 = print, keys = Reflect.ownKeys, desc = Reflect.getOwnPropertyDescriptor, apply = Reflect.apply, str = String, isArray = Array.isArray;
    const slice = String.prototype.slice, is = Object.is, make = Reflect.construct, defined = Object.create;
    let lines = 0, busy = false, seed = 12345;

    const show = (v, depth) => {
        switch (typeof v) {
        case "number": return is(v, -0) ? "-0" : str(v);
        case "string": return '"' + apply(slice, v, [0, 200]) + '"' + (v.length > 200 ? v.length : "");
        case "bigint": return str(v) + "n";
        case "symbol": return "symbol";
        case "function": return "function";
        case "object": break;
        default: return str(v);
        }
        if (v === null)
            return "null";
        let s = isArray(v) ? "[" : "{", n = 0, k = keys(v), own = k.length;
        for (let i = 0; i < k.length && n < 24; i++) {
            if (k[i] === "stack") {     /* a property of the error itself in node */
                own--;
                continue;
            }
            const d = desc(v, k[i]);
            if (d === undefined)
                continue;
            n++;
            s += (typeof k[i] === "symbol" ? "@" : k[i]) + ":" + ("value" in d ? depth > 0 && k[i] !== "message" ? show(d.value, depth - 1) : typeof d.value : "accessor") + " ";
        }
        return s + own + (isArray(v) ? "]" : "}");
    };
    const out = (tag, v) => {
        if (busy || lines > 3000)
            return;
        busy = true;
        lines++;
        let s;
        try { s = show(v, 2); } catch (e) { s = "?"; }
        busy = false;
        print0(tag + " " + s);
    };
    const failed = (tag, e) => {
        let s = "?";
        try { s = typeof e === "object" && e !== null && typeof e.name === "string" ? e.name + (e.name === "RangeError" || e.name === "InternalError" ? ": " + e.message : "") : show(e, 1); } catch (e) { }
        print0(tag + " throws " + s);
    };
    const values = [1, -1, 0, -0, NaN, 1 / 0, -1 / 0, 0.5, 2147483647, -2147483648, 2147483648, 4294967295, 9007199254740992, "", "0", "a", "\ud83d", "length", true, false,
        null, undefined, 10n];
    const fresh = [() => ({}), () => [], () => [1, , 3], () => [1.5, 2.5], () => ({ a: 1, x: 2, length: 3 }), () => () => 1, () => ({ valueOf() { return 3; } }),
        () => new Uint8Array(4), () => new Float64Array([1.5, NaN]), () => "abc" + str(1), () => ({ __proto__: null, 0: 1 })];
    const next = () => (seed = (seed * 1103515245 + 12345) % 2147483648) / 2147483648;
    const value = () => {
        const i = Math0(next() * (values.length + fresh.length));
        return i < values.length ? values[i] : fresh[i - values.length]();
    };
    const Math0 = Math.floor;

    globalThis.__p = out;
    globalThis.__v = value;
    /* `f` with the same kind of arguments until it is compiled, then with others */
    globalThis.__w = (f, kind) => {
        const of = i => kind === 0 ? i : kind === 1 ? i + 0.5 : kind === 2 ? "s" + i : kind === 3 ? { a: i, x: i, length: 2 } : [i, i + 1, i + 2];
        if (typeof f !== "function")
            return;
        for (let i = 0; i < 40; i++)
            try { const r = f(of(i), of(i + 1), of(i + 2)); if (i > 36) out("warm", r); } catch (e) { if (i > 36) failed("warm", e); }
        for (let i = 0; i < 12; i++) {
            const a = [of(i), of(i + 1), of(i + 2)];
            a[i % 3] = value();
            if (i > 8)
                a[0] = value(), a[1] = value();
            try { out("odd", i % 5 === 4 ? new f(a[0], a[1], a[2]) : f(a[0], a[1], a[2])); } catch (e) { failed("odd", e); }
        }
    };
    globalThis.__e = failed;
    /* collects, or makes so many objects that it happens by itself; what was freed too early is written over */
    const sizes = [0, 3, 40, 300, 300, 1500, 5000], collect = globalThis.gc;
    globalThis.__g = v => {
        const n = sizes[Math0(next() * sizes.length)], keep = [];
        if (next() < 0.5)
            collect();
        for (let i = 0; i < n; i++) {
            const o = i % 3 === 0 ? { z: i } : i % 3 === 1 ? [i, i] : { p: i, q: 1, r: 2, s: 3 };
            if (i % 8 === 0 && keep.length < 600)
                keep.push(o);
        }
        return v;
    };
    for (const name of keys(globalThis))
        if (typeof name === "string" && name.startsWith("assert") && typeof globalThis[name] === "function")
            globalThis[name] = name.includes("Throws") ? (f, ...a) => {
                try { out(name, typeof f === "function" ? f() : typeof f === "string" ? (0, eval)(f) : f); } catch (e) { failed(name, e); }
            } : (...a) => { for (let i = 0; i < a.length && i < 2; i++) out(name, a[i]); };
    globalThis.print = globalThis.console.log = (...a) => { for (let i = 0; i < a.length && i < 4; i++) out("print", a[i]); };
    globalThis.quit = () => { };
    Math.random = next;
    Date.now = () => 1700000000000;
    if (globalThis.performance)
        try { performance.now = () => 1; } catch (e) { }
}
"""

EDGES = ["0", "-0", "1", "-1", "2", "31", "32", "255", "0.5", "-1.5", "NaN", "Infinity", "-Infinity", "2147483647", "-2147483648", "2147483648", "4294967295",
         "4294967296", "9007199254740991", "1e300", "null", "undefined", "true", "false", '""', '"0"', '"a"', '"\\ud83d"', "10n", "{}", "[]", "[1,,3]", "(()=>1)",
         "({valueOf(){return 3}})", "Symbol.iterator", "new Uint8Array(3)", "__v()"]
OPS = [["+", "-", "*", "/", "%", "&", "|", "^", "<<", ">>", ">>>", "**"], ["<", "<=", ">", ">=", "==", "!=", "===", "!==", "in", "instanceof"], ["&&", "||", "??"],
       ["=", "+=", "-=", "*=", "/=", "%=", "|=", "&=", "^=", "<<=", ">>=", ">>>=", "??=", "||=", "&&="], ["++", "--"], ["let", "var", "const"], ["continue", "break"]]
# statements put between others; X and Y are names used close by, V a value
STATEMENTS = ["gc();", "X = V;", "X = Y;", "X.length = 0;", "X.length = 100;", "X[0] = V;", "X[X.length] = V;", "X[1.5] = Y;", "delete X[0];", "delete X.a;", "__g();", "X = __g(X);", "X = __g({ a: Y });", "X.a = V;", "X.x = Y;",
              "X.__proto__ = null;", "X.__proto__ = Y;", "X.__proto__ = [];", "Object.freeze(X);", "Object.preventExtensions(X);", "Object.seal(X);", "Object.assign(X, Y);",
              "Object.defineProperty(X, 'a', { get() { return V; }, configurable: true });", "Object.defineProperty(X, 0, { get() { gc(); return V; }, configurable: true });",
              "Object.defineProperty(X, 'length', { writable: false });", "X.push(V);", "X.pop();", "X.shift();", "X.unshift(V);", "X.reverse();", "X.splice(1, 1);", "X.fill(V);",
              "X.valueOf = () => { gc(); return V; };", "X.toString = () => V;", "X[Symbol.toPrimitive] = () => { Y = V; return V; };", "Array.prototype[1] = V;", "delete Array.prototype[1];",
              "Object.prototype.a = V;", "delete Object.prototype.a;", "%ArrayBufferDetach(X.buffer);", "X.buffer.resize(1);", "X = new Proxy(X, {});", "X = { ...X, a: V };", "X = [...X, V];",
              "X = X + Y;", "X = X | 0;", "X = -X;", "X = X[Y];", "X = X.a;", "X = '' + X;", "__p('x', X);", "__p('y', X + Y);", "__p('z', X == Y);", "__p('b', X ? 1 : 2);", "__w(X, 0);", "X(V, Y);",
              "X(Y);", "for (let i = 0; i < 60; i++) X = X + V;", "for (let i = 0; i < 60; i++) X(i, Y);", "for (let i = 0; i < 60; i++) X[i] = V;", "for (let k in X) __p('k', X[k]);",
              "for (const e of X) __p('e', e);", "arguments[0] = V;", "arguments.length = 0;", "if (X) Y = V;", "throw V;", "return X;", "eval('X = V');", "({ a: X, ...Y } = X);", "[X, Y] = [Y, X];"]
WRAPS = ["(X | 0)", "(X >>> 0)", "(+X)", "(-X)", "('' + X)", "(!X)", "(X && Y)", "(X ?? Y)", "[X][0]", "({ a: X }).a", "(X, Y)", "(X + V)", "(X * V)", "X[V]", "X.a", "X?.a", "Math.max(X, V)",
         "Math.min(Y, X)", "Math.floor(X)", "(X === X)", "(X < V ? X : Y)", "(~X)", "(typeof X)", "Number(X)", "String(X)", "(() => X)()", "Math.imul(X, V)", "(X % V)", "Object(X)"]
# each is an expression that is printed; F: makes and collects objects, O: a new value, N: a small number
CALLBACKS = ["new (class { a = (F, O); constructor() { F; } })()", "new (class { constructor() { F; return O; } })()", "new (class A { #p = O; static s = (F, O); get p() { F; return this.#p; } })().p",
             "new (class extends class { constructor() { F; } } { b = O; constructor() { super(F); F; } })()", "new (function () { F; })()", "new (function (a) { F; this.a = a; F; })(O)",
             "Reflect.construct(function () { F; }, [O, O], class { })", "Reflect.construct(class { constructor(...r) { F; this.r = r; } }, { length: N, get 0() { F; return O; } })",
             "[O, O, O, O].sort((a, b) => { F; return show(a) < show(b) ? -1 : 1; })", "[O, O, O].toSorted(() => { F; return N - 2; })", "[3, 1, 2].sort((a, b) => (F, { valueOf() { F; return a - b; } }))",
             "'abcab'.replace(/b/g, m => { F; return { toString() { F; return m + N; } }; })", "'a-b-c'.split({ [Symbol.split](s) { F; return [O, s]; } })", "'xay'.replace('a', () => (F, 'long text ' + N))",
             "[...'a1b2'.matchAll(/[a-z](\\d)/g)].map(m => (F, m))", "'k=v'.match(/(?<k>.)=(?<v>.)/).groups", "'aXbX'.replaceAll('X', (m, i) => (F, [i]))",
             "new Proxy(O, { get(t, k, r) { F; return O; } }).x", "Object.keys(new Proxy({ a: 1, b: 2 }, { ownKeys(t) { F; return ['a', 'b']; }, getOwnPropertyDescriptor(t, k) { F; return { value: O, enumerable: true, configurable: true }; } }))",
             "({ ...new Proxy({ a: 1, b: O }, { get(t, k) { F; return O; } }) })", "new (new Proxy(class { constructor(a) { F; this.a = a; } }, { construct(t, a) { F; return new t(O, ...a); } }))(O)",
             "'x' in new Proxy({}, { has() { F; return O; } })", "(new Proxy(function () { F; return O; }, { apply(t, th, a) { F; return t(...a); } }))(O)",
             "[...(function* () { yield O; F; yield (F, O); try { yield O; } finally { F; } })()]", "(() => { for (const x of (function* () { try { yield O; } finally { F; } })()) { F; return x; } })()",
             "(() => { const g = (function* () { const a = O, b = yield a; F; return [a, b]; })(); g.next(); F; return g.next(O).value; })()", "[...(function* () { yield* [O, O]; yield* (function* () { F; yield O; })(); })()]",
             "(() => { const g = (function* () { yield O; })(); g.next(); return [g.return((F, O)), g.next()]; })()",
             "[...{ [Symbol.iterator]() { let i = 0; F; return { next() { F; return i++ < N ? { value: O, done: false } : { value: O, done: true }; }, return() { F; return O; } }; } }]",
             "(() => { const [a, , b = (F, O), ...c] = { [Symbol.iterator]() { let i = 0; return { next() { F; return { value: i === 2 ? undefined : O, done: i++ > 4 }; }, return() { F; return {}; } }; } }; return [a, b, c]; })()",
             "(() => { const [a] = { [Symbol.iterator]() { return { next() { return { value: O }; }, return() { F; return O; } }; } }; F; return a; })()",
             "(() => { const { a = (F, O), ...r } = { get b() { F; return O; }, c: O }; return [a, r]; })()", "`${{ toString() { F; return 'q' + N; } }}${{ [Symbol.toPrimitive]() { F; return N; } }}`",
             "({ valueOf() { F; return N; } }) + ({ toString() { F; return 'w'; } })", "({ [Symbol.toPrimitive](h) { F; return h; } }) + O", "({ valueOf() { F; return 5n; } }) * 3n", "((s, ...v) => (F, [s, v]))`a${O}b${(F, O)}c`",
             "({ [(F, 'k' + N)]: O, get g() { F; return O; }, [{ toString() { F; return 'kk'; } }]: O })", "(() => { const o = { get x() { F; return N; }, set x(v) { F; this.y = [v, O]; } }; o.x += (F, N); o.x++; return o.y; })()",
             "Array.from({ length: 3 }, (x, i) => (F, O))", "Array.from(new Map([[O, O], [1, O]]), e => (F, e))", "[O, O].flatMap(x => (F, [x, O]))", "[1, 2, 3].reduce((a, x) => (F, [a, x]), O)", "[O, O, O].map(function (x) { F; return [this, x]; }, O)",
             "[O, O, O].filter(() => (F, O))", "[O, O].concat({ length: 2, get 0() { F; return O; }, [Symbol.isConcatSpreadable]: true })", "[4, 5].entries().map(x => (F, x)).toArray()", "[1, 2, 3].values().filter(() => (F, 1)).take(2).toArray()",
             "Object.fromEntries([[(F, 'a'), O], ['b', O]].values())", "Object.fromEntries({ [Symbol.iterator]() { let i = 0; return { next() { F; return { value: { get 0() { F; return 'k' + i; }, get 1() { F; return O; } }, done: i++ > 2 }; } }; } })",
             "Object.groupBy([O, O, O], (x, i) => (F, { toString() { F; return i % 2; } }))", "[...Map.groupBy([1, 2, 3], x => (F, x & 1 ? 'o' : O))]", "Object.assign({}, { get a() { F; return O; }, b: O }, O)",
             "[...new Map({ [Symbol.iterator]() { let i = 0; return { next() { F; return { value: [O, O], done: i++ > 2 }; } }; } })]", "[...new Set([O, O]).union(new Set([O]))]", "(() => { const m = new Map([[1, O], [2, O]]); m.forEach((v, k) => { F; if (k < 5) m.set(k + 2, O); m.delete(k); }); return [...m]; })()",
             "JSON.parse('{\"a\":[1,{\"b\":2}],\"c\":\"d\"}', function (k, v) { F; return k === 'b' ? O : v; })", "JSON.stringify({ a: { toJSON() { F; return [N, { b: N }]; } }, c: [1, 2] }, (k, v) => (F, v), 1)",
             "JSON.stringify({ get a() { F; return { get b() { F; return [N]; } }; } })", "(function () { F; return arguments; })(O, O)", "(function (a, b) { arguments[0] = O; F; return [a, b, arguments.length]; })(O, O)", "((...r) => (F, r))(O, (F, O), O)",
             "((a, b) => (F, [a, b])).apply(O, { length: 2, get 0() { F; return O; }, get 1() { F; return O; } })", "(function () { F; return this; }).bind(O, O)()", "((a, b, c) => (F, [a, b, c])).bind(O, O)((F, O), O)", "Math.max(...[1, 2, { valueOf() { F; return N; } }])",
             "((a = (F, O), b = [a, (F, O)]) => (F, b))()", "(() => { let r; try { F; throw O; } catch (e) { F; r = e; } finally { F; } return r; })()", "(() => { let s = ''; for (const k in { a: O, b: O, get c() { return F; } }) { F; s += k; } return s; })()",
             "(() => { const a = [O, O, O]; a.length = { valueOf() { F; return 2; } }; return a; })()", "[O, O, O].splice({ valueOf() { F; return 1; } }, 1, (F, O), O)", "[5, 6, 7].fill(O, { valueOf() { F; return 1; } })", "new Uint8Array({ length: 3, get 1() { F; return N; } })",
             "Float64Array.from([1, 2, 3], x => (F, { valueOf() { F; return x / N; } }))", "new Int16Array([3, 1, 2]).sort((a, b) => (F, a - b))", "[[O, [O]], [O]].flat({ valueOf() { F; return 2; } })", "(() => { const f = (x => () => x)(O); F; return f(); })()",
             "(() => { const fs = []; for (let i = O, n = 0; n < 3; n++) { fs.push(() => i); F; i = O; } return fs.map(f => f()); })()", "Object.defineProperty({}, (F, 'z'), { get value() { F; return O; }, get enumerable() { F; return 1; } })",
             "Object.defineProperties({}, { a: { get value() { F; return O; }, enumerable: true }, b: { value: O } }).a", "Object.create(O, { a: { value: (F, O), enumerable: true } })", "({ __proto__: { get a() { F; return this.b; } }, b: O }).a", "({ a: { b() { F; return this; } } }).a.b()",
             "(0, eval)('(() => { __g(); return { e: 1 }; })()')", "new Function('a', '__g(); return [a]')(O)", "Symbol.for('a' + N).description", "new Error('m', { get cause() { F; return O; } }).cause", "(o => { F; return o?.a?.[(F, 0)] ?? O; })({ a: [O] })", "[O].at({ valueOf() { F; return 0; } })",
             "(() => { class A { static { F; this.x = O; } static #q = O; static r() { F; return A.#q; } } return [A.x, A.r()]; })()", "(() => { const o = O; with (new Proxy({ v: O }, { has(t, k) { F; return k === 'v'; } })) { return [v]; } })()"]
# the same with functions that live as long as the program: what is known about them by the second call sends the engine other ways. @: the number of the pair
LASTING = [("function C@() { F; }", "new C@(O)"), ("function C@(a) { F; this.a = a; F; }", "new C@(O)"), ("function C@(a) { const f = () => a; try { F; } catch (e) { } this.f = f(); }", "new C@(O)"),
           ("function C@(a, b, c) { F; if (a) return; F; }", "new C@(N)"), ("class C@ { constructor() { F; } }", "new C@(O, O)"), ("class C@ { a = (F, O); b; #c = O; c() { F; return this.#c; } }", "new C@().c()"),
           ("class B@ { constructor(x) { F; this.x = x; } } class C@ extends B@ { y = O; constructor(x) { super((F, x)); F; } }", "new C@(O)"), ("class B@ { constructor() { F; } } class C@ extends B@ { }", "new C@(...[O])"),
           ("class B@ { constructor() { F; return O; } } class C@ extends B@ { z = (F, 1); }", "new C@()"), ("function C@() { F; return N; }", "Reflect.construct(C@, [O], Object)"),
           ("class C@ extends Array { constructor(...a) { F; super(...a); F; } }", "C@.from([O, O]).map(x => (F, x))"), ("class C@ extends Map { set(k, v) { F; return super.set(k, v); } }", "[...new C@([[1, O], [2, O]])]"),
           ("class C@ extends Error { constructor(m) { F; super(m, { cause: O }); } }", "new C@('m').cause"), ("class C@ extends Promise { constructor(f) { super(f); F; } }", "C@.resolve(O) instanceof C@"),
           ("const it@ = { [Symbol.iterator]() { let i = 0; return { next() { F; return { value: O, done: i++ > N }; }, return() { F; return O; } }; } };", "[...it@]"),
           ("const it@ = { *[Symbol.iterator]() { try { yield O; F; yield O; } finally { F; } } };", "(() => { const [a] = it@; F; return a; })()"), ("const it@ = { *[Symbol.iterator]() { yield O; F; yield O; } };", "(() => { const r = []; for (const x of it@) { F; r.push(x); } return r; })()"),
           ("function* g@(a) { F; const b = yield a; F; yield [a, b, O]; }", "(() => { const g = g@(O); return [g.next(), (F, g.next(O)), g.return(O)]; })()"), ("function* g@() { return (F, O); }", "g@().next()"),
           ("const o@ = { get x() { F; return O; }, set x(v) { F; this.y = v; }, m() { F; return O; } };", "(o@.x = O, F, [o@.x, o@.y, o@.m()])"), ("const p@ = new Proxy({}, { get(t, k) { F; return O; }, has() { F; return O; }, set(t, k, v) { F; t.v = v; return O; } });", "(p@.z = O, [p@.x, 'q' in p@])"),
           ("const c@ = { [Symbol.toPrimitive]() { F; return N; } };", "[O, c@ + 1, c@ < 3, `${c@}`, [5, 6, 7][c@]]"), ("const c@ = { valueOf() { F; return N; }, toString() { F; return 's'; } };", "[c@ * 2, c@ + O, c@ == 3, -c@]"),
           ("const s@ = (a, b) => { F; return a.v - b.v; };", "[{ v: 3 }, { v: 1 }, { v: 2 }].sort(s@)"), ("const r@ = m => { F; return m + 1; };", "['aba'.replace(/a/g, r@), O]"), ("const f@ = x => { F; return [x, O]; };", "[O, O, O].map(f@).flatMap(f@)"),
           ("function f@(...a) { F; return a; }", "f@(O, ...[O, (F, O)], O)"), ("function f@(a, b) { F; return arguments; }", "f@.apply(null, [O, O, O])"), ("const f@ = (function (a, b) { F; return [this, a, b]; }).bind(O, O);", "f@((F, O))"),
           ("const f@ = ({ a = (F, O), b: [c, d] = [O, (F, O)] } = {}) => { F; return [a, c, d]; };", "f@(__g(undefined))"), ("function C@() { F; if (!new.target) return O; }", "[new C@(), C@()]"), ("function C@(n) { this.n = n; if (n) this.c = new C@(n - 1); F; }", "new C@(N)")]
VALUES = ["{ a: N }", "[N, N]", "{ x: N, y: [N] }", "{ n: { a: 1 } }", "[{ k: N }]", "N", "'t' + N", "[]", "{}", "(() => N)", "{ get l() { return N; } }", "__g({ f: N })", "[N + 0.5]"]

def young(r):
    """A program of CALLBACKS, each in a function that is called often enough to be compiled."""
    def fill(s, depth):
        def one(m):
            if m.group() == "N":
                return str(r.choice([0, 1, 2, 3, 3, 4, 7]))
            if m.group() == "F":
                return "__g()" if r.random() < 0.6 else "__g(" + str(r.randrange(9)) + ")" if r.random() < 0.8 else "0"
            if depth < 2 and r.random() < 0.12:
                return "(" + fill(r.choice(CALLBACKS), depth + 1) + ")"
            v = fill(r.choice(VALUES), depth + 1)
            return "(" + v + ")"
        return re.sub(r"\b[FON]\b", one, s)
    out = ["const show = v => { try { return JSON.stringify(v) ?? typeof v; } catch (e) { return 'x'; } };"]
    for i in range(r.randrange(2, 7)):
        if r.random() < 0.5:
            made, use = (x.replace("@", str(i)) for x in r.choice(LASTING))
            out.append(fill(made, 0))
            e = fill(use, 0)
        else:
            e = fill(r.choice(CALLBACKS), 0)
        if r.random() < 0.3:
            e = "[" + e + ", " + fill(r.choice(CALLBACKS), 0) + "]"
        body = r.choice(["return E;", "const r = E; __g(); return r;", "let r; for (let i = 0; i < 3; i++) r = [r && 1, E]; return r;", "const a = O; const r = E; return [a, r];", "return [O, E, O];", "try { return E; } finally { __g(); }"])
        body = re.sub(r"\bE\b", lambda m: e, body.replace("O", fill("O", 1)))
        k = r.choice(["function f{0}(a) {{ {1} }}", "const f{0} = a => {{ {1} }};", "const f{0} = {{ m(a) {{ {1} }} }}.m;", "function f{0}(a) {{ const keep = () => a; {1} }}"]).format(i, body)
        out.append(k)
        out.append(f"for (let i = 0; i < {r.choice([2, 5, 12, 30])}; i++) try {{ const v = f{i}(i); __p('f{i}', v); }} catch (e) {{ __e('f{i}', e); }}")
    return "\n".join(out) + "\n"

KEYWORDS = set("""break case catch class const continue debugger default delete do else export extends finally for function if import in instanceof new return super switch this throw
try typeof var void while with yield let static async await of get set null true false undefined NaN Infinity eval arguments enum""".split())
# before these a slash begins a regular expression
BEFORE_REGEXP = set("return typeof case in of delete void throw new else do instanceof".split())

TOKEN = re.compile(r"""(?P<space>\s+|//[^\n]*|/\*.*?\*/)|(?P<string>"(?:[^"\\\n]|\\.)*"|'(?:[^'\\\n]|\\.)*')|(?P<number>0[xX][\da-fA-F_]+n?|0[bBoO][\d_]+n?|(?:\d[\d_]*\.?[\d_]*|\.\d[\d_]*)(?:[eE][+-]?\d+)?n?)
|(?P<name>[%\#]?[A-Za-z_$\u0080-\uffff][\w$\u0080-\uffff]*)|(?P<sign>>>>=|\.\.\.|===|!==|\*\*=|<<=|>>=|>>>|&&=|\|\|=|\?\?=|=>|==|!=|<=|>=|&&|\|\||\?\?|\?\.(?!\d)|\+\+|--|\+=|-=|\*=|/=|%=|&=|\|=|\^=|<<|>>|\*\*|.)""",
                   re.S | re.X)
REGEXP = re.compile(r"/(?![*/])(?:[^\\/\[\n]|\\.|\[(?:[^\]\\\n]|\\.)*\])+/[a-z]*")

def template_end(s, i):
    i += 1
    while i < len(s):
        if s[i] == "\\":
            i += 2
        elif s[i] == "`":
            return i + 1
        elif s.startswith("${", i):
            depth, i = 1, i + 2
            while i < len(s) and depth:
                if s[i] == "`":
                    i = template_end(s, i)
                    continue
                depth += (s[i] == "{") - (s[i] == "}")
                i += 1
        else:
            i += 1
    return i

def tokens(s):
    """[kind, text] of each piece; the texts together are `s`."""
    out, i, last = [], 0, ("sign", ";")
    while i < len(s):
        if s[i] == "`":
            j = template_end(s, i)
            t = ["template", s[i:j]]
        else:
            m = None
            if s[i] == "/" and (last[0] == "sign" and last[1] not in (")", "]", "}") or last[0] == "name" and last[1] in BEFORE_REGEXP):
                m = REGEXP.match(s, i)
            if m:
                t = ["regexp", m.group()]
            else:
                m = TOKEN.match(s, i)
                t = [m.lastgroup, m.group()]
            j = m.end()
        out.append(t)
        if t[0] != "space":
            last = t
        i = j
    return out

def closing(t, i):
    """The place of the bracket that closes the one at `i`."""
    depth = 0
    for j in range(i, len(t)):
        if t[j][0] == "sign":
            if t[j][1] in "([{":
                depth += 1
            elif t[j][1] in ")]}":
                depth -= 1
                if depth == 0:
                    return j
    return None

def statement_places(t):
    """Where a statement may stand: behind a semicolon or a closing brace that is directly in braces or in nothing, and behind the brace of a function."""
    out, stack, prev = [], [], None
    for i, (kind, s) in enumerate(t):
        if kind == "space":
            continue
        if kind == "sign":
            if s in "([{":
                stack.append(s)
                if s == "{" and prev in (")", "=>", "else", "do", "try", "finally"):
                    out.append(i + 1)
            elif s in ")]}":
                if stack:
                    stack.pop()
                if s == "}" and (not stack or stack[-1] == "{"):
                    out.append(i + 1)
            elif s == ";" and (not stack or stack[-1] == "{"):
                out.append(i + 1)
        prev = s
    return out

def names_near(t, i, r):
    out = []
    for j in range(max(0, i - 160), min(len(t), i + 60)):
        kind, s = t[j]
        if kind == "name" and s[0] not in "%#" and s not in KEYWORDS and not s.startswith("assert") and not (j and t[j - 1][1] in (".", "?.")):
            out.append(s)
    return out or ["globalThis"]

def fill(text, t, i, r):
    near = names_near(t, i, r)
    x, y = r.choice(near), r.choice(near)
    return re.sub(r"\b[XYV]\b", lambda m: x if m.group() == "X" else y if m.group() == "Y" else r.choice(EDGES), text)

def functions(t):
    """Named functions that stand in no brackets."""
    out, depth = [], 0
    for i, (kind, s) in enumerate(t):
        if kind == "sign":
            depth += (s in "([{") - (s in ")]}")
        elif depth == 0 and s == "function" and i + 2 < len(t) and t[i + 2][0] == "name":
            j = next((j for j in range(i, len(t)) if t[j][1] == "{"), None)
            j = j and closing(t, j)
            if j:
                out.append((i, j + 1, t[i + 2][1]))
    return out

def mutate(t, other, r):
    t = [list(x) for x in t]
    pick = lambda want: (lambda p: r.choice(p) if p else None)([i for i, x in enumerate(t) if want(x, i)])
    for _ in range(r.choice([1, 2, 3, 3, 5, 8, 14])):
        what = r.randrange(13)
        if what == 0:
            i = pick(lambda x, i: x[0] == "number")
            if i is not None:
                t[i][1] = r.choice(EDGES)
        elif what in (1, 2):
            i = pick(lambda x, i: any(x[1] in g for g in OPS))
            if i is not None:
                t[i][1] = r.choice(next(g for g in OPS if t[i][1] in g))
        elif what == 3:
            i = pick(lambda x, i: x[0] == "name" and x[1] not in KEYWORDS and x[1][0] not in "%#")
            if i is not None:
                t[i][1] = r.choice(names_near(t, i, r))
        elif what in (4, 5, 6):
            p = statement_places(t)
            i = r.choice(p) if p else len(t)
            s = fill(r.choice(STATEMENTS), t, i, r)
            if r.random() < 0.75 and not s.startswith(("return", "throw")):
                s = "try { " + s + " } catch (e) { __e('s', e); }"
            if r.random() < 0.3:
                n = r.choice([20, 40, 90])
                s = f"if ((globalThis.__c = (globalThis.__c | 0) + 1) === {n}) {{ {s} }}"
            t.insert(i, ["raw", "\n" + s + "\n"])
        elif what in (7, 8):
            i = pick(lambda x, i: x[0] == "name" and x[1] not in KEYWORDS and x[1][0] not in "%#" and not (i and t[i - 1][1] in (".", "?.", "function")) and
                     not (i > 1 and t[i - 2][1] in ("function", "let", "var", "const", "class")))
            if i is not None:
                x = t[i][1]
                t[i] = ["raw", re.sub(r"\bX\b", lambda m: x, fill(r.choice(WRAPS).replace("X", "X_"), t, i, r).replace("X_", "X"))]
        elif what == 9:
            p = statement_places(t)
            if len(p) > 3:
                k = r.randrange(len(p) - 1)
                part = t[p[k]:p[k + 1]]
                if r.random() < 0.4:
                    del t[p[k]:p[k + 1]]
                else:
                    at = r.choice(p)
                    t[at:at] = [list(x) for x in part]
        elif what == 10:
            f = functions(other)
            if f:
                a, b, name = r.choice(f)
                new = f"{name}_{r.randrange(100)}"
                part = [[k, new if s == name else s] for k, s in other[a:b]]
                at = r.choice([x for x in statement_places(t)] or [len(t)])
                t[at:at] = [["raw", "\n"]] + part + [["raw", f"\n__w({new}, {r.randrange(5)});\n"]]
        elif what == 11:
            i = pick(lambda x, i: x[0] == "number" and i > 1 and t[i - 1][1] in ("<", " ") and t[i - 2][1] in ("<", "<="))
            if i is not None:
                t[i][1] = r.choice(["30", "70", "150", "300"])
        else:
            i = pick(lambda x, i: x[0] == "string" or x[1] in ("null", "true", "false", "undefined"))
            if i is not None:
                t[i][1] = r.choice(EDGES)
    f = functions(t)
    for a, b, name in r.sample(f, min(len(f), 3)):
        t.append(["raw", f"\ntry {{ __w({name}, {r.randrange(5)}); }} catch (e) {{ __e('w', e); }}"])
    return "".join(x[1] for x in t)

MODES = [{"QJS_JIT_VERIFY": "1", "QJS_JIT_TICK": "5"}, {"QJS_JIT_TICK": "7", "QJS_JIT_EXIT_EVERY": "3"}, {"QJS_JIT_TICK": "3", "QJS_JIT_EXIT_EVERY": "11"},
         {"QJS_JIT_VERIFY": "1", "QJS_JIT_EXIT_EVERY": "3", "QJS_JIT_TICK": "1"}, {"QJS_JIT_TICK": "20", "QJS_JIT_VERIFY": "1"}, {"QJS_JIT_TICK": "2", "QJS_JIT_MODE": "base"}]
# what depends on the size of a frame, on time or on how much memory there is
UNSURE = re.compile(rb"call stack|stack overflow|out of memory|InternalError|allocation failed")
DEPTH = re.compile(rb"^(.*\n)\1{1000,}", re.M)       # a line from each level of a recursion that ends when the stack is full
SKIP = re.compile(r"WeakRef|FinalizationRegistry|setTimeout|Atomics\.wait|new Worker|Realm|import\(|^\s*(import|export) |performance|getTime|\.stack\b|d8\.file|WebAssembly|os\.|std\.|allocation failed|0x(?:7ff|fff)[0-9a-fA-F]{5}|(?i:stack_?(limit|overflow|size)|recurs)", re.M)

def limits():
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))

def limits_memory():
    limits()
    resource.setrlimit(resource.RLIMIT_DATA, (2 << 30, 2 << 30))

class Rig:
    def __init__(self, a):
        self.a = a
        self.nursery = "2" if getattr(a, "young", False) else None      # chunks: a small one is collected often
        v8 = os.path.join(HERE, "../v8")
        self.head = [a.v8, os.path.join(v8, "d8.js"), os.path.join(a.v8, "test/mjsunit/mjsunit.js"), os.path.join(a.dir, "prelude.js")]
        with open(self.head[-1], "w") as f:
            f.write(PRELUDE)

    def run(self, path, env, limit, shell=None):
        if self.nursery:
            env = {"QJS_Y_NCH": self.nursery, **env}
        env = {"PATH": "/usr/bin:/bin", "QJS_JIT_SYNC": "1", "ASAN_OPTIONS": "detect_leaks=0:exitcode=99:allocator_may_return_null=1:hard_rss_limit_mb=3000", **env}
        try:
            p = subprocess.run([shell or self.a.shell, *self.head, path], env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=limit,
                               preexec_fn=limits if shell else limits_memory)
            return p.returncode, p.stdout, p.stderr
        except subprocess.TimeoutExpired:
            return "time", b"", b""

    def node(self, path):
        """What node prints for one of the programs of young()."""
        host = "const vm = require('vm'), fs = require('fs'); const log = console.log; globalThis.print = (...a) => log(...a); " \
               "for (const f of process.argv.slice(1)) try { vm.runInThisContext(fs.readFileSync(f, 'utf8'), { filename: f }); } catch (e) { console.log('Uncaught'); process.exit(1); }"
        try:
            p = subprocess.run(["node", "--expose-gc", "-e", host, self.head[-1], path], env={"PATH": os.environ["PATH"]}, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE, timeout=30, preexec_fn=limits)
            return p.returncode, p.stdout, p.stderr
        except subprocess.TimeoutExpired:
            return "time", b"", b""

    def verdict(self, path, modes, node=False):
        """None: nothing to see. (kind, mode, two outputs) else."""
        off = self.run(path, {"QJS_JIT_MODE": "off"}, 4)
        if off[0] == "time" or b"SyntaxError" in off[1][-400:]:
            return "void", None, off, off
        if off[0] not in (0, 1):
            return ("void" if UNSURE.search(off[1] + off[2]) else "crash without the JIT"), {"QJS_JIT_MODE": "off"}, off, off
        if UNSURE.search(off[1]):
            return "void", None, off, off
        if node:
            on = self.node(path)
            if on[0] == 0 and off[0] == 0 and on[1] != off[1]:
                return "node", None, off, on
        for m in modes:
            on = self.run(path, m, 40)
            if on[0] == "time":
                return "slow", m, off, on
            if UNSURE.search(on[1] + on[2]):
                continue
            if on[0] not in (0, 1):
                return "crash", m, off, on
            if on[0] != off[0] or on[1] != off[1] and DEPTH.sub(rb"\1", on[1]) != DEPTH.sub(rb"\1", off[1]):
                return "difference", m, off, on
        return None

    def reduce(self, text, kind, mode, path, until):
        """Leaves out all that is not needed for the same kind of failure: statements first, then single pieces."""
        def still(s):
            with open(path, "w") as f:
                f.write(s)
            v = self.verdict(path, [mode] if mode and mode.get("QJS_JIT_MODE") != "off" else [], kind == "node")
            return v is not None and v[0] == kind
        best = text
        for unit in ("lines", "statements", "tokens"):
            if unit == "lines":
                split = lambda s: s.splitlines(True)
            elif unit == "statements":
                def split(s):
                    t = tokens(s)
                    p = [0, *statement_places(t), len(t)]
                    return ["".join(x[1] for x in t[a:b]) for a, b in zip(p, p[1:])]
            else:
                split = lambda s: [x[1] for x in tokens(s) if not (x[0] == "space" and x[1].startswith("/"))]
            parts = split(best)
            size = max(1, len(parts) // 2)
            while size >= 1 and time.time() < until:
                i = 0
                while i < len(parts) and time.time() < until:
                    less = parts[:i] + parts[i + size:]
                    if still("".join(less)):
                        parts = less
                    else:
                        i += size
                size = size // 2
            best = "".join(parts)
        with open(path, "w") as f:
            f.write(best)
        return best

def where(rig, path, mode, err):
    """The names a crash is sorted by: those of the address checker, or the text of the assertion."""
    m = re.search(rb"(\S+:\d+: [^\n]*Assertion[^\n]*|jit: [^\n]*)", err)
    if m:
        return m.group(1).decode(errors="replace")[:200]
    if rig.a.asan:
        r = rig.run(path, mode, 120, rig.a.asan)
        f = re.findall(rb"#\d+ 0x\w+ in (\S+)", r[2])
        kind = re.search(rb"(AddressSanitizer: \S+|runtime error: [^\n]*)", r[2])
        return ((kind.group(1).decode() if kind else f"exit {r[0]}") + " " + " < ".join(x.decode() for x in f[:5]))[:300]
    return "?"

def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("shell"); p.add_argument("v8")
    p.add_argument("--dir", default="mutate-out"); p.add_argument("--first", type=int, default=1); p.add_argument("--count", type=int, default=10**9)
    p.add_argument("--seconds", type=float, default=200); p.add_argument("--jobs", type=int, default=3); p.add_argument("--asan"); p.add_argument("--only", type=int)
    p.add_argument("--no-reduce", action="store_true"); p.add_argument("--young", action="store_true"); p.add_argument("--node", action="store_true")
    a = p.parse_args()
    a.dir, a.shell, a.v8 = map(os.path.abspath, (a.dir, a.shell, a.v8))
    os.makedirs(a.dir, exist_ok=True)
    rig, corpus = Rig(a), []
    for f in sorted(glob.glob(os.path.join(a.v8, "test/mjsunit/**/*.js"), recursive=True)) + sorted(glob.glob(os.path.join(HERE, "*.js"))):
        if os.path.getsize(f) < 20000 and "/wasm/" not in f and "/tools/" not in f:
            s = open(f, encoding="utf-8", errors="replace").read()
            if not SKIP.search(s):
                corpus.append((f, s))
    end, seen = time.time() + a.seconds, {}

    def one(seed):
        if time.time() > end:
            return seed, "end", None, None
        r = random.Random(seed)
        (f, s), (_, o) = r.choice(corpus), r.choice(corpus)
        path = os.path.join(a.dir, f"{seed}.js")
        for _ in range(5):      # until one is a program at all
            text = young(r) if a.young else mutate(tokens(s), tokens(o), r)
            with open(path, "w", encoding="utf-8", errors="replace") as h:
                h.write("if (0) {\n" + text + "\n}")
            if b"SyntaxError" not in rig.run(path, {"QJS_JIT_MODE": "off"}, 4)[1][-400:]:
                break
        with open(path, "w", encoding="utf-8", errors="replace") as h:
            h.write(text)
        modes = r.sample(MODES, 2)
        v = rig.verdict(path, modes, a.young and a.node)
        if v is None or v[0] == "void":
            if a.only is None:
                os.unlink(path)
            return seed, "ok" if v is None else "void", None, None
        kind, mode, off, on = v
        name = where(rig, path, mode, on[2]) if "crash" in kind else ""
        if kind != "slow" and not a.no_reduce and seen.setdefault((kind, name), 0) < 3:
            seen[kind, name] += 1
            low = path[:-3] + ".min.js"
            rig.reduce(text, kind, mode, low, min(end + 40, time.time() + 90))
            v = rig.verdict(low, [mode] if mode else [], kind == "node") or v
            off, on = v[2], v[3]
        x, y = off[1].splitlines(), on[1].splitlines()
        k = next((k for k in range(min(len(x), len(y))) if x[k] != y[k]), min(len(x), len(y)))
        first = f"{x[k:k+1]} / {y[k:k+1]}"
        with open(path[:-3] + ".txt", "w") as h:
            h.write(f"{f}\n{kind} {mode} {name}\noff {off[0]}, on {on[0]}\n{first}\n{on[2][-3000:].decode(errors='replace')}\n")
        return seed, kind, f"{os.path.basename(f)} {mode} {name}", first

    count, seeds = {}, [a.only] if a.only is not None else range(a.first, a.first + a.count)
    with ThreadPoolExecutor(a.jobs) as pool:
        at = iter(seeds)
        todo = set()
        last = a.first
        import concurrent.futures as cf
        while True:
            while len(todo) < a.jobs * 2 and time.time() < end and (s := next(at, None)) is not None:
                todo.add(pool.submit(one, s)); last = s
            if not todo:
                break
            done, todo = cf.wait(todo, return_when=cf.FIRST_COMPLETED)
            for d in done:
                seed, kind, what, first = d.result()
                count[kind] = count.get(kind, 0) + 1
                if what:
                    print(f"{seed}: {kind}: {what}\n    {first[:300]}", flush=True)
    print(f"programs {len(corpus)}, seeds {a.first} to {last}: {count}")
    return 1 if any(k not in ("ok", "void", "end", "slow") for k in count) else 0

if __name__ == "__main__":
    sys.exit(main())
