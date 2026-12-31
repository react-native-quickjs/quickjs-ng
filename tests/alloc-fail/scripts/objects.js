out = (function () {
    const o = {}, a = [], n = [];
    for (let i = 0; i < 40; i++) { o["k" + i] = { i, s: "v" + i }; a.push(i, "s" + i, i / 3); n[i * 7] = i; }
    delete o.k3; Object.freeze(o.k4); Object.defineProperty(o, "g", { get() { return a.length; }, enumerable: true });
    const b = { ...o, z: [...a.slice(5, 9), ...n.filter(Boolean)] };
    a.splice(3, 5, { x: 1 }, 2); a.sort((x, y) => String(x) < String(y) ? -1 : 1); a.unshift(9); a.length = 50;
    return Object.keys(b).length + "," + b.g + "," + b.z.join() + "," + a.length + Object.entries(b.k5) + a.concat([1], n).length;
})();
