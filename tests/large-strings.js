// What string functions return for long strings, in many orders. With a store for large strings (JS_SetLargeStore, qjs --large-store) their characters are
// moved out of memory and back while this runs; the sum of all results is the same.
let seed = 12345, sum = 0, turns = 6000;

function rnd(n) {
    seed = (Math.imul(seed, 1103515245) + 12345) & 0x7fffffff;
    return (seed >> 8) % n;
}
function add(v) {
    if (typeof v === 'string') {
        let h = v.length, step = v.length > 400 ? 1 + (v.length / 97 | 0) : 1;
        for (let i = 0; i < v.length; i += step)
            h = (Math.imul(h, 31) + v.charCodeAt(i)) | 0;
        v = h;
    } else if (Array.isArray(v)) {
        add(v.length);
        for (let i = 0; i < v.length; i += 1 + (v.length / 7 | 0))
            add(v[i] === undefined ? 'undefined' : String(v[i]));
        return;
    }
    sum = (Math.imul(sum, 16777619) ^ Number(v)) | 0;
}
function word() {
    let s = '', n = 1 + rnd(9);
    while (n-- > 0)
        s += String.fromCharCode(rnd(40) === 0 ? 0x410 + rnd(32) : 97 + rnd(26));
    return s;
}
const keep = [];
function make() {
    const w = word() + ' ', n = rnd(4) === 0 ? rnd(90000) : rnd(3000);
    let s;
    switch (rnd(8)) {
    case 0: return w.repeat(n / w.length + 1);
    case 1: return w.padEnd(n, word());
    case 2: return word().padStart(n, w);
    case 3: return Array(n / w.length + 1 | 0).fill(w).join(word());
    case 4: s = ''; for (let i = 0; i < 40; i++) s += w.repeat(n / w.length / 40 + 1); return s;
    case 5: s = w; while (s.length < n) s = s + word(); return s;
    case 6: return JSON.stringify({ a: w.repeat(n / w.length + 1), b: [w, '\n"\u0416'] });
    default: s = JSON.parse(JSON.stringify([w.repeat(n / w.length + 1), '\\' + w.repeat(n / w.length + 1)])); return s[rnd(2)];
    }
}
const ops = [
    (s, t, a, b) => s.slice(a, b), (s, t, a, b) => s.substring(a, b), (s, t, a, b) => s.substr(a, b - a), (s, t, a) => s.slice(-a),
    (s, t, a) => s.charCodeAt(a), (s, t, a) => s.charAt(a), (s, t, a) => s.at(-a), (s, t, a) => s.codePointAt(a) ?? -1, (s, t, a) => s[a] ?? 'none',
    (s, t, a) => s.indexOf(s.slice(a, a + 1 + rnd(300))), (s, t, a) => s.indexOf(word(), a), (s, t, a) => s.lastIndexOf(s.slice(a, a + 5)),
    (s, t, a) => s.includes(t.slice(a, a + 3)), (s, t, a) => s.startsWith(s.slice(a, a + 40), a), (s, t, a) => s.endsWith(s.slice(-7)),
    (s, t) => s + t, (s, t) => s.concat(t, '!', t.slice(0, 5)), (s, t) => `${t}-${s}`, (s, t, a) => s.slice(0, a) + s.slice(a) === s, (s, t) => s < t, (s, t) => s === t,
    (s, t) => s.toUpperCase(), (s) => (' ' + s + '  ').trim(), (s) => s.replace(/[aeiou]+/g, '<$&>'), (s) => s.replaceAll(' ', '_'), (s) => s.replace(' ', (m) => m + m),
    (s) => s.split(' '), (s) => s.split(/\s+/, 20), (s) => (s.match(/\w{3,}/g) || []).length, (s) => /(\w+) (\w+)$/.exec(s)?.[1] ?? 'no', (s) => s.search(/z\w/),
    (s, t) => new Map([[s, 1], [t, 2]]).get(s.slice(0, 9) + s.slice(9)), (s, t, a) => ({ [s]: a })[s.slice(0)], (s) => encodeURIComponent(s.slice(0, 5000)), (s) => escape(s),
    (s) => decodeURIComponent(encodeURI(s.slice(0, 9000))), (s) => s.normalize('NFD'), (s) => s.isWellFormed(), (s) => [...s].length, (s) => JSON.parse(JSON.stringify(s)) === s,
    (s) => String(s) === s.toString(), (s) => new String(s).length, (s) => Object(s)[3] ?? 'none', (s) => typeof s, (s) => (s ? 1 : 0) + s.length, (s) => s.localeCompare(s + 'a'),
    (s) => { let n = 0; for (const c of s) { n += c.length; if (n > 50) break; } return n; }, (s) => parseInt(s) || 7, (s) => [s, s, 1].join('+'), (s) => [s].includes(s + ''),
    (s, t, a) => { let r = s; for (let i = 0; i < 20; i++) r += 'x' + i; return r; }, (s, t, a) => { let r = ''; for (let i = a; i < a + 60; i++) r = s[i] + r; return r; },
    (s) => { switch (s) { case 'no': return 1; case s.slice(0, 1) + s.slice(1): return 2; } return 3; }, (s) => Object.keys({ [s]: 1 })[0].length,
];
for (let i = 0; i < turns; i++) {
    if (keep.length < 24 || rnd(5) === 0)
        keep[keep.length < 24 ? keep.length : rnd(24)] = make();
    const s = keep[rnd(keep.length)], t = keep[rnd(keep.length)], a = rnd(s.length + 2), b = rnd(s.length + 2), r = ops[rnd(ops.length)](s, t, a, b);
    add(r);
    if (typeof r === 'string' && r.length > 30 && r.length < 200000 && rnd(3) === 0)
        keep[rnd(keep.length)] = r;
}
keep.forEach(add);
if (sum !== 778387727)
    throw new Error('sum is ' + sum);
