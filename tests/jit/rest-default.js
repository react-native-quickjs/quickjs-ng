// A parameter with a default value in front of a rest parameter, in a call that is inlined: the values the rest array and `arguments` are made
// of have to outlive the branch that sets the default.
function assert(a, b) { if (a !== b) throw new Error(`${a}, not ${b}`); }
function add(p, c) { return p + c; }
function rest(a, b = a * 2, ...r) { return a + b + r.length + r.reduce(add, 0); }
function args(a, b = a * 2) { return arguments.length > 1 ? arguments[arguments.length - 1] : b; }
function count(a, b, c) { if (b === undefined) a = 5; return arguments.length + (arguments[2] | 0); }
function all(a, b, c) { if (b === undefined) a++; return sum.apply(null, arguments); }
function sum(a, b, c) { return (a | 0) + (b | 0) + (c | 0); }
function main() {
    for (let i = 0; i < 20000; i++) {
        assert(rest(i), 3 * i);
        assert(rest(i, 1), i + 1);
        assert(rest(i, undefined, 1, 2, 3), 3 * i + 9);
        assert(args(i), 2 * i);
        assert(args(i, undefined, 7), 7);
        assert(count(i, i & 1 ? undefined : 1, 40), 43);
        assert(all(i, i & 1 ? undefined : 1, 40), i & 1 ? i + 40 : i + 41);
    }
}
main();
