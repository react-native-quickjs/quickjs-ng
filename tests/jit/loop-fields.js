// Loops that write some fields and read others: a field is read again only where the loop can change it, whatever name the object has there. And values that a
// loop never changed until late.
function assert(a, b, what) { if (!Object.is(a, b)) throw new Error(what + ": " + String(a) + " instead of " + String(b)); }
class P { constructor(input) { this.input = input; this.pos = 0; this.end = 0; this.next = null; this.x = 1.5; } }
const text = "ab cd_9 $x   zz", W = 3000;

{   // a field is read while its neighbour is written
    P.prototype.word = function () { let word = "", start = this.pos; while (this.pos < this.input.length) { const c = this.input.charCodeAt(this.pos); if (c === 32) break; if (c === 92) { word += this.input.slice(start, this.pos) + "!"; start = this.pos + 1; } this.pos++; } return word + this.input.slice(start, this.pos); };
    P.prototype.skip = function () { while (this.pos < this.input.length && this.input.charCodeAt(this.pos) === 32) ++this.pos; };
    const words = (s) => { const p = new P(s), l = []; while (p.pos < p.input.length) { p.skip(); if (p.pos < p.input.length) l.push(p.word()); } return l.join("|"); };
    for (let i = 0; i < W; i++) assert(words(text), "ab|cd_9|$x|zz", "words");
    assert(words("a\\b c\\\\d"), "a!b|c!!d", "a way that was never taken"); for (let i = 0; i < W; i++) assert(words("a\\b c"), "a!b|c", "and now often");
    let rope = "ab"; for (let i = 0; i < 600; i++) rope = rope + (i % 7 ? "c" : " "); assert(words(rope), rope.trimEnd().split(" ").join("|"), "a string in parts");
    assert(words("\u4e2d\u6587 ab"), "\u4e2d\u6587|ab", "wide"); assert(words(""), "", "empty");
}
{   // the loop swaps the string itself, now and then
    const f = (p, other, at) => { let n = 0; while (p.pos < p.input.length) { n += p.input.charCodeAt(p.pos); p.pos++; if (p.pos === at) p.input = other; } return n; };
    for (let i = 0; i < W; i++) { const p = new P("aaaa"); assert(f(p, "bbbbbb", i % 50 === 49 ? 2 : -1), i % 50 === 49 ? 97 * 2 + 98 * 4 : 97 * 4, "swapped"); }
}
{   // two names for one object, and for two
    const f = (a, b, n) => { let s = 0; for (let i = 0; i < n; i++) { b.end = i; s += a.end; a.pos = s; } return s; }, g = (a, b, n) => { let s = 0; for (let i = 0; i < n; i++) { b.end = i; s += a.pos; } return s; };
    for (let i = 0; i < W; i++) {
        const a = new P(""), b = i % 3 ? new P("") : a; a.end = 7; a.pos = 2;
        assert(f(a, b, 5), a === b ? 10 : 35, "the same field"); a.pos = 2; assert(g(a, b, 5), 10, "another field"); assert(b.end, 4, "what is left there");
    }
}
{   // a loop that gives the object new fields, so that its fields move
    const f = (o, n) => { let s = 0; for (let i = 0; i < n; i++) { s += o.a; o.b = i; if (i === 3) { o.c = 1; o.d = 2; o.e = 3; o.f = 4; o.g = 5; } if (i === 5) o.a = 100; } return s; };
    for (let i = 0; i < W; i++) assert(f({ a: 1, b: 0 }, i & 1 ? 3 : 8), i & 1 ? 3 : 206, "fields that move");
}
{   // a store that runs code, and a getter in place of the field
    const f = (o, n) => { let s = 0; for (let i = 0; i < n; i++) { o.b = i; s += o.a; } return s; };
    for (let i = 0; i < W; i++) assert(f({ a: 1, b: 0 }, 6), 6, "plain");
    const o = { a: 1, set b(v) { this.a = v; }, get b() { return 0; } }; for (let i = 0; i < W; i++) { o.a = 1; assert(f(o, 6), 15, "a setter that writes the other one"); }
    let t = 0; const q = { get a() { return ++t; }, b: 0 }; assert(f(q, 6), 21, "a getter");
    const fz = Object.freeze({ a: 2, b: 1 }); let r; try { r = f(fz, 4); } catch (e) { r = e instanceof TypeError ? 8 : e; } assert(r, 8, "frozen");
}
{   // calls in between
    let o; const bump = () => { o.a++; }, f = (n) => { let s = 0; for (let i = 0; i < n; i++) { o.b = i; if (i & 1) bump(); s += o.a; } return s; };
    for (let i = 0; i < W; i++) { o = { a: 0, b: 0 }; assert(f(6), 9, "a call that writes it"); }
    const g = (p, k) => { let s = 0; for (let i = 0; i < 6; i++) { p.b = i; p[k] = i; s += p.a; } return s; };
    for (let i = 0; i < W; i++) assert(g({ a: 1, b: 0, c: 0 }, "c"), 6, "a name in a variable"); assert(g({ a: 1, b: 0, c: 0 }, "a"), 15, "that is now the other one");
}
{   // objects and arrays in the field: they stay alive as long as they are used
    const f = (o, n) => { let s = 0; while (o.i < n) { s += o.list[o.i % o.list.length].v; o.i++; if (o.i === 4) o.list = [{ v: 10 }]; } return s; };
    for (let i = 0; i < W; i++) assert(f({ i: 0, list: [{ v: 1 }, { v: 2 }] }, 8), 46, "a list that is replaced");
    const h = (n) => { let first = null, last = null; for (let i = 0; i < n; i++) { const p = new P(i); p.next = last; last = p; if (first === null) first = p; first.end = i; } let c = 0; for (let p = last; p; p = p.next) { c += p.input; p.pos = c; } return c + first.end; };
    for (let i = 0; i < W / 3; i++) assert(h(20), 209, "a chain");
}
{   // values that a loop leaves alone until late: a string, a number, an object, a flag
    const f = (a, late) => { let s = "", n = 0, o = null, flag = false, c = 0; for (let i = 0; i < a.length; i++) { if (a[i] === late) { s += "x"; n += 0.5; o = { i }; flag = !flag; } c += a[i] + (flag ? 1000 : 0) + n; } return s + c + (o ? o.i : "none"); };
    const l = [1, 2, 3, 4]; for (let i = 0; i < W; i++) assert(f(l, 9), "10none", "never"); assert(f(l, 3), "x" + (10 + 2000 + 1) + "2", "once"); for (let i = 0; i < W; i++) assert(f(l, i & 1 ? 3 : 9), i & 1 ? "x20112" : "10none", "often");
    const g = (v, n) => { let r = ""; while (n-- > 0) if (n === 1000) r += v; return r + v; };
    for (let i = 0; i < W; i++) assert(g(i & 1 ? "ab" : "c", 5), i & 1 ? "ab" : "c", "an empty string and one more"); assert(g(5, 3), "5", "and a number"); assert(g(null, 3), "null", "and null"); assert(g({ toString: () => "o" }, 3), "o", "and an object"); assert(g("z", 2000), "zz", "and the way in the loop");
}
