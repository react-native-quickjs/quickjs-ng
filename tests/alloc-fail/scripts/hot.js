out = (function () {
    function P(x, y) { this.x = x; this.y = y; } P.prototype.add = function (o) { return new P(this.x + o.x, this.y + o.y); };
    function sum(a) { let s = 0; for (let i = 0; i < a.length; i++) s += a[i]; return s; }
    let p = new P(0, 0.5), one = new P(1, 2), a = [], s = "", o = {};
    for (let i = 0; i < 6000; i++) { p = p.add(one); if (i % 60 === 0) { a.push(i); s += "q"; o = { i, o: null }; } }
    let t = 0; for (let k = 0; k < 60; k++) t += sum(a);
    return [p.x, p.y, t, s.length, o.i, a.map((x) => (() => x)).length].join();
})();
