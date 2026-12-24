// A function called for the first time runs a baseline program. A loop that gets hot in it goes on in the optimized program, and the second call
// runs that one from the start. Each function here is made anew from its source, called twice, and has to give the same result both times.
"use strict";

const N = 40000; // more than the loop heads that a baseline program passes

function same(actual, expected, what) {
    const a = JSON.stringify(actual), e = JSON.stringify(expected);
    if (a !== e)
        throw new Error(`${what}: got ${a}, expected ${e}`);
}

function check(what, source, expected, ...args) {
    const f = (0, eval)(`(${source})`);
    same(f(...args), expected, what + ", first call");
    same(f(...args), expected, what + ", second call");
}

const sum = N * (N - 1) / 2;

// a loop with values under it on the operand stack: the iterator, the discriminant of a switch, a finally's return address
check("in for-of", `function (n) {
    let s = 0, log = [];
    for (const k of [1, 2, 3]) {
        for (let i = 0; i < n; i++)
            s += k;
        log.push(s);
    }
    return log;
}`, [N, 3 * N, 6 * N], N);

check("for-of itself is hot, and is left", `function (n) {
    let closed = 0, s = 0;
    const it = { [Symbol.iterator]() { let i = 0; return { next() { return { value: i++, done: false }; }, return() { closed++; return {}; } }; } };
    for (const v of it) {
        if (v === n)
            break;
        s += v;
    }
    return [s, closed];
}`, [sum, 1], N);

check("in a switch", `function (n) {
    let s = 0;
    switch (n % 2) {
    case 0:
        for (let i = 0; i < n; i++)
            s += i;
        break;
    default:
        s = -1;
    }
    return s;
}`, sum, N);

check("in try, catch and finally", `function (n) {
    let a = 0, b = 0, c = 0;
    try {
        for (let i = 0; ; i++) {
            if (i === n)
                throw new RangeError("end");
            a += i;
        }
    } catch (e) {
        for (let i = 0; i < n; i++)
            b += e instanceof RangeError ? 1 : 0;
    } finally {
        for (let i = 0; i < n; i++)
            c += 2;
    }
    return [a, b, c];
}`, [sum, N, 2 * N], N);

check("in a finally that a return runs through", `function (n) {
    let log = [], s = 0;
    const f = () => {
        try {
            return "value";
        } finally {
            for (let i = 0; i < n; i++)
                s += i;
            log.push(s);
        }
    };
    log.push(f());
    return log;
}`, [sum, "value"], N);

check("return out of nested loops with a finally each", `function (n) {
    const log = [];
    const f = () => {
        for (const a of [1, 2]) {
            try {
                for (const b of [3, 4]) {
                    try {
                        for (let i = 0; ; i++)
                            if (i === n)
                                return [a, b, i];
                    } finally {
                        log.push("inner");
                    }
                }
            } finally {
                log.push("outer");
            }
        }
    };
    log.push(f());
    return log;
}`, ["inner", "outer", [1, 3, N]], N);

// captured variables: the closures made before the loop goes on elsewhere and after it see the same variable
check("captured variables", `function (n, arg) {
    let x = 0, get = () => x, fs = [];
    const set = (v) => { x = v; arg = v + 1; };
    for (let i = 0; i < n; i++) {
        x++;
        if (i % (n / 4) === 0)
            fs.push(() => i);
        if (i === n - 2)
            set(1000);
    }
    return [x, get(), arg, fs.map((f) => f())];
}`, [1001, 1001, 1001, [0, N / 4, N / 2, 3 * N / 4]], N, 5);

check("the arguments object", `function (n) {
    let s = 0;
    for (let i = 0; i < n; i++)
        s += arguments[1] + arguments.length;
    return s;
}`, 9 * N, N, 7);

// a read before the initialization, before and after the loop goes on in the other program
check("reads before initialization", `function (n) {
    let errors = 0, good = 0;
    for (let i = 0; i < n; i++) {
        try {
            if (i % 2)
                good += early;
            else
                good++;
        } catch (e) {
            if (!(e instanceof ReferenceError))
                throw e;
            errors++;
        }
        let early = 1;
        good += early;
    }
    return [errors, good];
}`, [N / 2, N + N / 2], N);

check("a variable initialized in the middle of the loop's run", `function (n) {
    let errors = 0, read = () => late;
    for (let i = 0; i < n; i++) {
        try {
            read();
        } catch (e) {
            errors += e instanceof ReferenceError;
        }
    }
    let late = 3, s = 0;
    for (let i = 0; i < n; i++)
        s += read();
    return [errors, s];
}`, [N, 3 * N], N);

check("a write before the initialization", `function (n) {
    let errors = 0;
    for (let i = 0; i < n; i++) {
        try {
            v = i;
        } catch (e) {
            errors += e instanceof ReferenceError;
        }
        let v = 0;
    }
    return errors;
}`, N, N);

// the stack shapes, whose moves a baseline program makes for real
check("stack shapes", `function (n) {
    let a = 1, b = 2, c = 3, o = { p: 0, q: null, 5: 1 }, k = "p", r = [];
    for (let i = 0; i < n; i++) {
        [a, b, c] = [b, c, a];
        [o.p, o.q] = [o.q, o.p];
        o[k] = o[k] ?? i;
        o[5]++;
    }
    r.push(a, b, c, o[5]);
    r.push(o.p++, ++o.p, o[k]--, --o[k]);
    r.push(a = b = c = 9, o[k] = a += b);
    r.push((o.z ??= 4) + (o.z &&= 5) + (o.z ||= 6), o.z);
    r.push(o?.p, o?.nope?.x, delete o[k], o[k]);
    const { p = 7, ...rest } = o;
    r.push(p, Object.keys(rest).sort().join());
    r.push(\`\${a}\${b}\`, ((x, y) => x - y)(a ? b : c, a && 2));
    return r;
}`, [2, 3, 1, N + 1, 0, 2, 2, 0, 9, 18, 14, 5, 18, null, true, null, 7, "5,q,z", "189", 7], N);

check("super, private names and accessors", `function (n) {
    class A { get v() { return this.w; } set v(x) { this.w = x; } m(x) { return x + 1; } }
    class B extends A {
        #h = 0;
        static #s = 1;
        run(n) {
            for (let i = 0; i < n; i++) {
                super.v = i;
                this.#h += super.m(i) - super["v"];
                B.#s++;
            }
            return [super.v++, super["v"], this.#h++, ++this.#h, B.#s, #h in this];
        }
    }
    return new B().run(n);
}`, [N - 1, N, N, N + 2, N + 1, true], N);

// more arguments than the call instruction holds, and a call deep in an expression
check("wide calls", `function (n) {
    const count = function () { return arguments.length + arguments[arguments.length - 1]; };
    let s = 0;
    for (let i = 0; i < n; i++)
        s++;
    return [count(${Array.from({ length: 300 }, (_, i) => i).join()}), count(...[1, 2], ...[3]), s,
            [1, [2, [3, count(4, count(5, count(6, s)))]]]];
}`, [599, 6, N, [1, [2, [3, N + 6]]]], N);

// where an error comes from: the position is the same in both programs
{
    const make = () => (0, eval)(`(function (n) {
        for (let i = 0; i < n; i++) {
            if (i === n - 1)
                null.x;
        }
    })`);
    const positions = new Set();
    const at = (f, n) => {
        try {
            f(n);
        } catch (e) {
            positions.add(e.stack.match(/:(\d+:\d+)\)?$/m)[1]);
        }
    };
    const f = make();
    at(f, 1); // the baseline program
    at(f, 1); // the optimized one
    at(make(), N); // entered at the loop
    same(positions.size, 1, "positions " + [...positions]);
}

// generators and async functions are entered again in the middle
{
    const make = () => (0, eval)(`(function* (n) {
        let s = 0;
        try {
            for (let i = 0; i < n; i++) {
                s += i;
                if (i % (n / 2) === 0)
                    s += yield s;
            }
        } finally {
            yield -s;
        }
    })`);
    for (const g of [make(), make()]) {
        const it = g(N);
        const seen = [it.next().value, it.next(1).value, it.next(2).value, it.next().done];
        same(seen, [0, N / 2 * (N / 2 + 1) / 2 + 1, -(sum + 3), true], "generator");
        same([...g(2)].length, 3, "generator, second call");
    }
}
