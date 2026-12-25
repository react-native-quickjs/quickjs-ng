/* An element an array does not have is undefined, until a prototype has one, or the array gets another prototype. */
function get(a, i) { return a[i]; }
function count(a, n) { let c = 0; for (let i = 0; i < n; i++) if (!get(a, i)) c++; return c; }
const a = new Array(64); for (let i = 0; i < 64; i += 3) a[i] = { i };
/* the same where every register holds something that is needed right before and right after */
function many(a, n, p) {
    let sum = 0, none = 0;
    for (let i = 0; i < n; i++) {
        const b = p + i | 0, c = b ^ 3, d = c + b | 0, f = d ^ b, g = f + c | 0, h = g ^ d, j = h + f | 0, k = j ^ g, l = k + h | 0, m = l ^ j, o = m + k | 0, q = o ^ l;
        const e = a[i];
        const r = b + c + d + f + g + h + j + k + l + m + o + q | 0;
        const e2 = a[i + 1];
        sum = (sum ^ r) + (b * 3 + c * 5 + d * 7 + f * 9 + g * 11 + h * 13 + j * 17 + k * 19 + l * 23 + m * 29 + o * 31 + q | 0) | 0;
        if (e) sum = sum + e.i | 0; else none++;
        if (e2) sum = sum ^ e2.i; else none += 2;
        p = p + q | 0;
    }
    return [sum, none, p];
}
let last; for (let r = 0; r < 3000; r++) last = many(a, 80, r);
console.log(last.join());
/* and what changes it, for good */
let s = 0;
for (let r = 0; r < 3000; r++) s += count(a, 80);
console.log(s, get(a, 1), get(a, 70), get(a, -1), get(a, 2 ** 31), get(a, 4294967295));
a[-1] = 'neg'; a[4294967295] = 'big';
console.log(get(a, -1), get(a, 4294967295));
const b = new Array(8); Object.setPrototypeOf(b, { __proto__: Array.prototype, 2: 'two' });
console.log(get(b, 2), get(b, 3), count(b, 8));
Object.prototype[5] = 'five';
console.log(get(a, 5), get([], 5), get(a, 4), count(a, 64)); delete Object.prototype[5];
Array.prototype[7] = 'seven';
console.log(get(a, 7), get([1], 7), get(a, 8), count(a, 64)); delete Array.prototype[7];
console.log(get(a, 7), count(a, 80));
Object.defineProperty(Array.prototype, 10, { get() { return this.length; }, configurable: true });
console.log(get(a, 10), get([1, 2], 10));
