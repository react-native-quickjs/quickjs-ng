// Long strings whose characters go to a store and come back (run.c sets one for this name)
var out;
(() => {
    const a = 'first text, '.repeat(1500), b = '\u0416econd-'.repeat(1200), list = [a, b, JSON.stringify([a.slice(0, 9000), b.slice(9)])];
    let s = '', r = [];
    for (let i = 0; i < 40; i++)
        s += a.slice(i, i + 300);
    list.push(s, s + b, [a, s].join('|'), a.toUpperCase(), 'x'.padStart(6000, 'yz'));
    for (const t of list) {
        r.push(t.length, t.charCodeAt(5000), t[5001], t.at(-2), t.codePointAt(4200), t.indexOf('t,', 4000), t.includes('nowhere'), t.slice(4090, 4100));
        r.push(t.slice(10, 9000).length, t === t.slice(0, 4500) + t.slice(4500), t < a, new Map([[t, 1]]).get(t.slice(0, 50) + t.slice(50)));
        r.push(t.split('t').length, t.replace(/t+/g, '--').length, /(\w+)\W*$/.exec(t)?.[1], `${t}!`.length, t.concat(a, 'z').length, String(t).lastIndexOf('e'));
    }
    out = r.join();
})();
