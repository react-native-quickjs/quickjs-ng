// Functions with for-await loops, computed class members, dynamic import and assignments to names nobody declared run compiled.
const log = [];
async function* ag(n) { for (let i = 0; i < n; i++) yield i; }
async function fa(n) { let t = 0; for await (const v of ag(n)) { if (v === 7) continue; t += v; } return t; }
async function brk(n) { let closed = 0; const it = { [Symbol.asyncIterator]() { let i = 0; return { next() { return { value: i++, done: false }; }, return() { closed++; return {}; } }; } };
    let t = 0; for (let k = 0; k < n; k++) { for await (const v of it) { if (v > 3) break; t += v; } } return t + ' ' + closed; }
async function thr(n) { let c = 0; for (let k = 0; k < n; k++) { try { for await (const v of [1, Promise.reject(k), 3]) c += v; } catch (e) { c += e; } } return c; }
async function sync(n) { let t = 0; for (let k = 0; k < n; k++) for await (const v of [k, Promise.resolve(1)]) t += v; return t; }
function cls(n) {
    let t = 0;
    for (let i = 0; i < n; i++) {
        const k = 'm' + (i & 3);
        class C { [k](x) { return x + i; } get ['g' + (i & 1)]() { return i; } static [k]() { return 2; } ['f' + 1] = i; }
        const D = class extends C { [k](x) { return super[k](x) * 2; } };
        const o = { [k](x) { return x; }, get [k + 'g']() { return 3; }, async *[Symbol.iterator]() {} };
        const d = new D; t += d[k](1) + d['g' + (i & 1)] + C[k]() + d.f1 + o[k](4) + o[k + 'g'] + (C.name === 'C') + D.name.length + o[k].name.length;
    }
    return t;
}
class S { set v(x) { this.w = x; } } class T extends S { put(k, x) { super[k] = x; super[k + 'z'] = x; return this.w + this.vz; } }
function sup(n) { const o = new T; let t = 0; for (let i = 0; i < n; i++) t += o.put('v', i); return t; }
async function imp(n) { let c = 0; for (let i = 0; i < n; i++) { try { await import('./no-such-file-' + (i & 1) + '.js'); } catch (e) { c++; } } return c; }
const un = new Function('n', 'let t = 0; for (let i = 0; i < n; i++) { undeclaredName = i; undeclaredName += 2; undeclaredName ??= 5; t += undeclaredName; } delete globalThis.undeclaredName; try { undeclaredName += 1; } catch (e) { t += e.name; } return t;');
(async () => {
    for (let r = 0; r < 4; r++) log.push(await fa(400), await brk(80), await thr(80), await sync(150), cls(400), sup(2000), await imp(20), un(2000));
})().then(() => console.log(log.join('\n')), e => console.log('failed', e.stack));
