/* Programs that once gave a wrong result in compiled code. */
{   /* a getter is replaced by another one */
    const P = function (x) { this.x = x; };
    Object.defineProperty(P.prototype, "dbl", { get() { return this.x * 2; }, configurable: true });
    const p = new P(5);
    let sum = 0;
    for (let j = 0; j < 9000; j++) { sum += p.dbl; if (j == 6000) Object.defineProperty(P.prototype, "dbl", { get() { return 31; } }); }
    print(sum);
}
{   /* a private method of an object that has none, called for nothing but the exception */
    class A { constructor(v) { this.x = v; } m(k) { return this.#priv(); } #priv() { return 5; } }
    const a = new A(1);
    let s = 0;
    for (let i = 0; i < 9000; i++) s += a.m(i);
    for (let i = 0; i < 9000; i++) try { s += A.prototype.m.call({ x: 1 }); } catch (e) { s += 1; }
    print(s);
}
{   /* variables a finally block assigns, in loops whose blocks do not stand in order */
    const f = (a, o) => { let m; try { for (const e of a) try { if (e > 99) return e; } finally { m = o; o++; } } catch { } return m; };
    const g = (a, n) => { let m; for (const e of a) try { try { if (e == 2) continue; } catch { } finally { try { m = n; n += 2; } catch { } } } catch { } return m; };
    const h = k => { let m = 1; try { L: for (let i = 0; i < 5; i++) { for (let j = 0; j < 3; j++) { try { if (j == k) continue L; if (i == k) break L; } finally { m = m * 3 + j | 0; } } } } catch { } return m; };
    let s = 0;
    for (let i = 0; i < 9000; i++) s = (s * 7 + f([1, i & 3, i % 120], i) + g([1, 2, 3], i) + h(i % 6)) | 0;
    print(s);
}
{   /* a variable read before it is set, below a call from compiled code */
    let n = 0;
    const f = p => { const o = { a: p.b, c: 1 }; let { a: x, zz: y = +x > y } = o; return y; }, g = q => { let r = f(q); return r; };
    for (let i = 0; i < 5000; i++) try { g({ b: i }); } catch (e) { n += e.name.length; }
    print(n);
}
{   /* a try block that is left for the interpreter where nothing was compiled yet */
    let n = 0;
    const f = o => { try { let { a, zz = o.b } = o; n += zz; } catch { n++; } return n; };
    for (let i = 0; i < 6000; i++) f(i < 5000 ? { a: 1, b: 2 } : i & 1 ? { a: 1, b: 2, zz: 5 } : null);
    print(n);
}
{   /* doubles that change places at a loop's edge, more of them than there are registers */
    const f = (n, z) => {
        let a = .5, b = 1.5, c = 2.5, d = 3.5, e = 4.5, g = 5.5, h = 6.5, i = 7.5, j = 8.5, k = 9.5, l = 10.5, m = 11.5, o = 12.5, p = 13.5, q = 14.5, r = 15.5, s = 16.5, t = 17.5;
        for (let x = 0; x < n; x++) {
            const y = a; a = b; b = c; c = d; d = e; e = g; g = h; h = i; i = j; j = k; k = l; l = m; m = o; o = p; p = q; q = r; r = s; s = t; t = y + z;
        }
        return a + 2 * b + 3 * c + 4 * d + 5 * e + 6 * g + 7 * h + 8 * i + 9 * j + 10 * k + 11 * l + 12 * m + 13 * o + 14 * p + 15 * q + 16 * r + 17 * s + 18 * t;
    };
    let u = 0;
    for (let i = 0; i < 300; i++) u += f(i, .25);
    print(u);
}
{   /* the same with calls in the loop, so that they lie in memory */
    const a = [1, 2, Infinity];
    const f = () => { let m = -0, c = 0; for (let i = 0; i < 60; i++) { m--; for (const e of a) { c++; } } try { } catch { } return m * 1000 + c; };
    let u = 0;
    for (let i = 0; i < 500; i++) u += f();
    print(u);
}
