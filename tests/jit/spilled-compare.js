// a branch on `===` with a long constant string, where the other operand has been put on the stack and the characters have to be compared
let seen = 0;
function note(x) { seen += x; return seen & 1; }
function kind(o, a, b, c, d) {
    const s = o.s;
    let e = a + 1, f = b + 2, g = c + 3, h = d + 4, i = a ^ b, j = b ^ c, k = c ^ d, l = d ^ a;
    for (let q = 0; q < 2; q++) { note(e); note(f); e += g; f += h; g ^= i; h ^= j; }
    if (s === 'sizeofx') return e + f;
    note(i); note(j);
    if (s === 'constexpr') { note(k); return -(e + f + g + h + i + j + k + l); }
    note(l);
    if (s !== 'a rather long constant') return i + j + k + l;
    return e + f + g + h + i + j + k + l;
}
const make = t => (t + ' ').slice(0, -1).split('|')[0];
const words = ['constexpr', 'sizeofx', 'a rather long constant', 'a rather long constanT', 'constexpR', 'x', ''];
let r = 0;
for (let n = 0; n < 60000; n++) r = (r * 7 + kind({ s: make(words[n % words.length]) }, n, n + 1, n + 2, n + 3)) | 0;
print(r, seen);
print(kind({ s: 5 }, 1, 2, 3, 4), kind({ s: null }, 1, 2, 3, 4), kind({ s: 'const' + 'expr' }, 1, 2, 3, 4));
