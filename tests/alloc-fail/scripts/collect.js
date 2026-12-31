out = (function () {
    let live = []; for (let k = 0; k < 3; k++) for (let i = 0; i < 9000; i++) { const x = { i, s: "s" + i % 50 }; x.me = { x, f: () => x }; if (i % 90 === 0) live.push(x); }
    let n = 0; for (const x of live) n += x.me.f().i; return live.length + "," + n;
})();
