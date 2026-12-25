// An iterator that throws from its own `next` is not closed; one that is left by a throw in the loop's body is. `run` works on the interpreter's
// frame (its generator and closures need one), where the step of the loop is another one than in a function without a frame.
let log = [];
function iterator(at, how) {
    let k = 0;
    return { [Symbol.iterator]() { return this; }, next() { if (++k === at && how === 'next') throw new RangeError(); return { value: k, done: k > 6 }; },
             return() { log.push('closed'); return {}; } };
}
function* gen(at) { for (let i = 1; i < 5; i++) { if (i === at) throw new RangeError(); yield i; } }
function run() {
    function* g(n) { try { for (var i = 0; i < n; i++) { var got = yield i; if (got) log.push('got' + got); } return 'done'; } finally { log.push('fin' + n); } }
    var it = g(1);
    it.next(); it.next('x'); it.next();
    var custom = { [Symbol.iterator]() { var k = 0; return { next() { k++; if (k == 3) throw new TypeError(); return { value: k, done: k > 4 }; }, return() { log.push('closed'); return {}; } }; } };
    try { for (var v of custom) { if (v == 4) break; } } catch (e) { log.push(e.name); }
    return log.splice(0).join();
}
function plain(it, at) {
    try { for (const v of it) if (v === at) throw new TypeError(); } catch (e) { log.push(e.name); }
    const s = log.join();
    log = [];
    return s;
}
function assert(a, b) { if (a !== b) throw new Error(`${a}, not ${b}`); }
for (let i = 0; i < 3000; i++) {
    assert(run(), 'gotx,fin1,TypeError');
    assert(plain(iterator(3, 'next'), 0), 'RangeError');
    assert(plain(iterator(0, ''), 3), 'closed,TypeError');
    assert(plain(gen(3), 0), 'RangeError');
}
